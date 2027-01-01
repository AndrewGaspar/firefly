// Scale only transient camera results. Never write a preference, camera
// object, save, or projection matrix.
#include "comfort.h"
#include "settings.h"
#include "log.h"

#include <windows.h>
#include <MinHook.h>

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string_view>

namespace comfort {
namespace {
constexpr bool first = std::string_view(MOD_ID) == "firefly";

struct Getter { DWORD rva, signature; };
struct Layout {
    DWORD timestamp, imageSize;
    Getter shake;
    DWORD caller;
    Getter conditional, standard;
    DWORD slots[13]; // conditional, then 12 ordinary virtual getters
};
constexpr Layout builds[] = {
    {0x685bebe1, 0x8451000, {0x6ace70, 0xa3172eaf}, 0x6acac3,
     {0x6c1ef0, 0x758b6cb6}, {0x1680078, 0x632ec1ee},
     {0x2a13328, 0x2d27cc8, 0x2d28ed8, 0x2d292f0, 0x2d2a600, 0x2d2ad68, 0x2d2b240,
      0x2d2eb58, 0x2d2f698, 0x2d2fab0, 0x2d30448, 0x2d30860, 0x2d30c78}},
    {0x685bf099, 0x844b000, {0x6adab0, 0xd5928c9e}, 0x6ad703,
     {0x6c2dc0, 0x17dd0ea6}, {0x167edfc, 0x8c452071},
     {0x2a0e2c8, 0x2d22ca0, 0x2d23eb0, 0x2d242c8, 0x2d255d8, 0x2d25d40, 0x2d26218,
      0x2d29b40, 0x2d2a658, 0x2d2aa98, 0x2d2b430, 0x2d2b848, 0x2d2bc60}},
    {0x687df976, 0x9a68000, {0x1f24990, 0x9e083aa8}, 0x1f2467e,
     {0x1fd9a40, 0xfe5099c4}, {0x7e4540, 0x11f5e5fa},
     {0x2fbf808, 0x2c0c0c8, 0x2c0ddb0, 0x2c0e3d8, 0x2c10958, 0x2c11578, 0x2c11c68,
      0x2c16c20, 0x2c17e98, 0x2c182d8, 0x2c18e90, 0x2c192e0, 0x2c19740}},
    {0x687dfaa4, 0x9aa0000, {0x1f4f2a0, 0x79fcc1a2}, 0x1f4ef8e,
     {0x2008770, 0xc92a54cd}, {0x7e8810, 0x025ec7b6},
     {0x2ff4a68, 0x2c41248, 0x2c42f30, 0x2c43558, 0x2c45ad8, 0x2c466f8, 0x2c46de8,
      0x2c4bda0, 0x2c4d018, 0x2c4d458, 0x2c4e010, 0x2c4e460, 0x2c4e8c0}}
};

bool matches(const BYTE* base, Getter fn, size_t length) {
    uint32_t hash = 2166136261u;
    for (size_t i = 0; i < length; ++i)
        hash = (hash ^ base[fn.rva + i]) * 16777619u;
    return hash == fn.signature;
}

std::atomic<bool> shakeInstalled, fovInstalled;
float (*originalShake)();
using Fov = float (*)(const BYTE*);
Fov originalConditional, originalStandard;

template<bool shake> float scaled(float value, float scale) {
    if (!std::isfinite(value) || value <= 0) return value;
    const float result = scale == 1.f ? value : value * scale;
    static std::atomic<float> previous{-1.f};
    if (previous.load(std::memory_order_relaxed) != scale && previous.exchange(scale) != scale)
        modLog("Comfort %s scale=%.3f native=%.5f effective=%.5f",
               shake ? "camera_shake" : "fov_scale", scale, value, result);
    return result;
}

float shake() {
    const float value = originalShake();
    return scaled<true>(value, settings::get().cameraShake);
}

float standard(const BYTE* camera) {
    const float value = originalStandard(camera);
    return fovInstalled ? scaled<false>(value, settings::get().fovScale) : value;
}

float conditional(const BYTE* camera) {
    const float value = originalConditional(camera);
    float overrideValue;
    std::memcpy(&overrideValue, camera + (first ? 0x758 : 0x1ff8), sizeof overrideValue);
    if (overrideValue > 0 || !fovInstalled) return value;
    return scaled<false>(value, settings::get().fovScale);
}

bool replace(void** slot, void* expected, void* next) {
    DWORD old;
    if (!VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &old)) return false;
    auto before = InterlockedCompareExchangePointer(slot, next, expected);
    DWORD unused;
    VirtualProtect(slot, sizeof(void*), old, &unused);
    return before == expected;
}

bool installFov(BYTE* base, const Layout& b) {
    if (!matches(base, b.conditional, 35) || !matches(base, b.standard, 17)) return false;
    originalConditional = reinterpret_cast<Fov>(base + b.conditional.rva);
    originalStandard = reinterpret_cast<Fov>(base + b.standard.rva);
    auto slot = [&](size_t i) { return reinterpret_cast<void**>(base + b.slots[i]); };
    auto original = [&](size_t i) { return reinterpret_cast<void*>(i ? originalStandard : originalConditional); };
    auto hook = [](size_t i) { return reinterpret_cast<void*>(i ? standard : conditional); };
    for (size_t i = 0; i < std::size(b.slots); ++i)
        if (*slot(i) != original(i)) return false;
    for (size_t i = 0; i < std::size(b.slots); ++i) {
        if (replace(slot(i), original(i), hook(i))) continue;
        while (i) {
            --i;
            replace(slot(i), hook(i), original(i));
        }
        return false;
    }
    return true;
}

bool installShake(BYTE* base, const Layout& b) {
    const auto* call = base + b.caller;
    int32_t offset;
    std::memcpy(&offset, call + 1, sizeof offset);
    if (*call != 0xe8 || int64_t(b.caller) + 5 + offset != b.shake.rva ||
        !matches(base, b.shake, 94)) return false;
    auto status = MH_Initialize();
    if (status == MH_OK || status == MH_ERROR_ALREADY_INITIALIZED)
        status = MH_CreateHook(base + b.shake.rva, reinterpret_cast<void*>(&shake),
                               reinterpret_cast<void**>(&originalShake));
    if (status == MH_OK) status = MH_EnableHook(base + b.shake.rva);
    if (status != MH_OK) modLog("Comfort shake hook: %s", MH_StatusToString(status));
    return status == MH_OK;
}
}

bool available() { return shakeInstalled.load(); }
bool fovAvailable() { return fovInstalled.load(); }

void init() {
    auto* base = reinterpret_cast<BYTE*>(GetModuleHandleW(nullptr));
    auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
    auto* pe = reinterpret_cast<IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
    for (size_t i = 0; i < std::size(builds); ++i) {
        const auto& b = builds[i];
        if ((i < 2) != first || b.timestamp != pe->FileHeader.TimeDateStamp ||
            b.imageSize != pe->OptionalHeader.SizeOfImage) continue;
        shakeInstalled = installShake(base, b);
        fovInstalled = installFov(base, b);
        break;
    }
    modLog("Comfort hooks: camera_shake=%d fov_scale=%d", int(available()), int(fovAvailable()));
}
}
