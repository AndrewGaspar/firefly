// The renderer gets a new copy of display settings. Override that copy only.
// The game's menu, ScreenInfo writer, and save data retain the player's values.
#include <windows.h>
#include <MinHook.h>

#include <atomic>
#include <cstdint>
#include <cstring>
#include <string_view>

#include "graphics.h"
#include "log.h"
#include "settings.h"

namespace graphics {
namespace {
constexpr bool first = std::string_view(MOD_ID) == "firefly";

struct Layout {
    DWORD timestamp, imageSize, copyCall;
};
// Regular and low-CPU-feature executables, respectively.
constexpr Layout builds[] = {
    {0x685bebe1, 0x8451000, 0x11c53a5}, {0x685bf099, 0x844b000, 0x11c77c9},
    {0x687df976, 0x9a68000, 0x02a1b00}, {0x687dfaa4, 0x9aa0000, 0x02a1b60}
};
constexpr size_t effects = first ? 0x258 : 0x248;
constexpr size_t rendererSettings = first ? 0x13770 : 0x13548;

using Copy = BYTE* (*)(BYTE*, const BYTE*);
Copy original;
const BYTE* global;
const BYTE* returnSite;
std::atomic<bool> installed;
std::atomic<bool> noNativeFg;

struct Effects {
    float chromatic, grain, dirt;
};

bool valid(float x) { return x >= 0 && x <= 1; }

BYTE* snapshot(BYTE* dst, const BYTE* src) {
    const void* caller = __builtin_return_address(0);
    BYTE* result = original(dst, src);
    // This same constructor is used to save and restore options in menus.
    // Accept only the renderer's copy, after the constructor has completed.
    if (caller != returnSite || src != global || result != dst || !dst || dst == src) return result;
    if constexpr (first) {
        // FrameGenerationMode in Display::LoadScreenInfo / SaveScreenInfo.
        uint32_t mode;
        std::memcpy(&mode, src + 0xec, sizeof mode);
        noNativeFg.store(mode == 0, std::memory_order_relaxed);
    }
    Effects current;
    std::memcpy(&current, dst + effects, sizeof current);
    if (!valid(current.chromatic) || !valid(current.grain) || !valid(current.dirt)) return result;
    auto s = settings::get();
    const Effects requested{s.chromaticAberration, s.filmGrain, s.lensDirt};
    Effects next{
        valid(s.chromaticAberration) ? s.chromaticAberration : current.chromatic,
        valid(s.filmGrain) ? s.filmGrain : current.grain,
        valid(s.lensDirt) ? s.lensDirt : current.dirt
    };
    if (std::memcmp(&current, &next, sizeof current))
        std::memcpy(dst + effects, &next, sizeof next);
    static std::atomic<unsigned> frames;
    unsigned n = ++frames;
    static thread_local Effects previous{-1, -1, -1};
    static thread_local Overrides previousRender = followGame;
    if (n == 1 || n == 120 || std::memcmp(&previous, &requested, sizeof previous)) {
        modLog("Graphics snapshot %u: chromatic=%g->%g grain=%g->%g dirt=%g->%g", n,
               current.chromatic, next.chromatic, current.grain, next.grain, current.dirt, next.dirt);
        previous = requested;
    }
    for (size_t i = 0; i < s.render.size(); ++i) {
        const auto& entry = renderOptions[i];
        const int value = s.render[i];
        bool changed = previousRender[i] != value;
        if (value == -1 && !changed && n != 1) continue;
        int before = entry.apply(dst, first, value);
        if (changed || n == 1)
            modLog("Graphics snapshot %u: %s=%d->%d", n, entry.id, before,
                   before < 0 || value < 0 ? before : value);
        previousRender[i] = value;
    }
    return result;
}

int32_t displacement(const BYTE* ptr) {
    int32_t value;
    std::memcpy(&value, ptr, sizeof value);
    return value;
}

// Check both ends of the copy call, the global source address and the
// destination field in the render context. Never fall back to a guessed RVA.
BYTE* resolve() {
    auto* base = reinterpret_cast<BYTE*>(GetModuleHandleW(nullptr));
    auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
    auto* pe = reinterpret_cast<IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
    const DWORD size = pe->OptionalHeader.SizeOfImage;
    const DWORD timestamp = pe->FileHeader.TimeDateStamp;
    for (size_t i = 0; i < 4; ++i) {
        if ((i < 2) != first) continue;
        const auto& b = builds[i];
        if (timestamp != b.timestamp || size != b.imageSize) continue;
        auto* call = base + b.copyCall;
        auto* store = call + (first ? 31 : 20);
        if (std::memcmp(call - 10, "\x48\x8d\x15", 3) ||
            std::memcmp(call - 3, "\x48\x8b\xc8\xe8", 4) ||
            std::memcmp(call + 5, "\x48\x8b\xc8\xeb\x03", 5) ||
            std::memcmp(store, "\x48\x89\x88", 3) ||
            displacement(store + 3) != int32_t(rendererSettings)) break;
        const int64_t source = int64_t(b.copyCall) - 3 + displacement(call - 7);
        const int64_t target = int64_t(b.copyCall) + 5 + displacement(call + 1);
        if (source < 0 || source + 0x1000 > size || target < 0 || target + 0x100 > size) break;
        if (std::memcmp(base + target, "\x48\x89\x5c\x24\x08\x57\x48\x83\xec\x20\x8b\x02", 12)) break;
        returnSite = call + 5;
        global = base + source;
        return base + target;
    }
    modLog("Graphics snapshot unavailable: unrecognized executable or copy sequence (%lx, %lx)", timestamp, size);
    return nullptr;
}
}

bool available() { return installed.load(); }
bool nativeFgDisabled() { return first && noNativeFg.load(std::memory_order_relaxed); }

void init() {
    auto* copy = resolve();
    if (!copy) return;
    auto status = MH_Initialize();
    if (status == MH_OK || status == MH_ERROR_ALREADY_INITIALIZED)
        status = MH_CreateHook(copy, reinterpret_cast<void*>(&snapshot), reinterpret_cast<void**>(&original));
    if (status == MH_OK) status = MH_EnableHook(copy);
    installed.store(status == MH_OK);
    modLog("Graphics snapshot hook: %s", MH_StatusToString(status));
}
}
