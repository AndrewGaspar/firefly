// The renderer gets a new copy of display settings. Override that copy only.
// The game's menu, ScreenInfo writer, and save data retain the player's values.
#include <windows.h>
#include <MinHook.h>

#include <atomic>
#include <cstdint>
#include <cstring>
#include <string_view>

#include "graphics.h"
#include "dlss.h"
#include "log.h"
#include "settings.h"

namespace graphics {
namespace {
constexpr bool first = std::string_view(MOD_ID) == "firefly";

struct Layout {
    DWORD timestamp, imageSize, copyCall;
    DWORD refreshCall = 0;
};
// Regular and low-CPU-feature executables, respectively.
constexpr Layout builds[] = {
    {0x685bebe1, 0x8451000, 0x11c53a5, 0x11ca0c9}, {0x685bf099, 0x844b000, 0x11c77c9, 0x11cc4ed},
    {0x687df976, 0x9a68000, 0x02a1b00}, {0x687dfaa4, 0x9aa0000, 0x02a1b60}
};
constexpr size_t effects = first ? 0x258 : 0x248;
constexpr size_t rendererSettings = first ? 0x13770 : 0x13548;

using Copy = BYTE* (*)(BYTE*, const BYTE*);
Copy original;
const BYTE* global;
const BYTE* returnSite;
std::atomic<bool> observed;
std::atomic<bool> noNativeFg;
const Layout* build;
std::atomic<bool> refreshHook;
std::atomic<bool> refreshDlaa;
const BYTE* refreshReturn;
bool (*needsRefresh)(void*);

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
    observed.store(true, std::memory_order_relaxed);
    auto s = settings::get();
    Effects next{
        valid(s.chromaticAberration) ? s.chromaticAberration : current.chromatic,
        valid(s.filmGrain) ? s.filmGrain : current.grain,
        valid(s.lensDirt) ? s.lensDirt : current.dirt
    };
    if (std::memcmp(&current, &next, sizeof current))
        std::memcpy(dst + effects, &next, sizeof next);
    static std::atomic<unsigned> frames;
    unsigned n = ++frames;
    // Render jobs migrate across many threads. Log one snapshot per edit.
    static std::atomic<unsigned> revision;
    bool changed = revision.exchange(s.graphicsRevision, std::memory_order_relaxed) != s.graphicsRevision;
    if (n == 1 || n == 120 || changed) {
        modLog("Graphics snapshot %u: chromatic=%g->%g grain=%g->%g dirt=%g->%g", n,
               current.chromatic, next.chromatic, current.grain, next.grain, current.dirt, next.dirt);
    }
    for (size_t i = 0; i < s.render.size(); ++i) {
        const auto& entry = renderOptions[i];
        const int value = s.render[i];
        if (value == -1 && !changed && n != 1) continue;
        int before = entry.apply(dst, first, value);
        if (changed || n == 1)
            modLog("Graphics snapshot %u: %s=%d->%d", n, entry.id, before,
                   before < 0 || value < 0 ? before : value);
    }
    return result;
}

int32_t displacement(const BYTE* ptr) {
    int32_t value;
    std::memcpy(&value, ptr, sizeof value);
    return value;
}

// Part I asks this once per frame. A positive result sends it through
// its own wait, queue drain, Streamline release and reallocation sequence.
// Never initiate resource teardown on the presentation or SDK thread.
bool dirty(void* frame) {
    bool changed = needsRefresh(frame);
    if (__builtin_return_address(0) != refreshReturn || !frame || !dlss::superResolutionActive())
        return changed;
    const auto s = settings::get();
    if (s.mfg > 1 || !nativeFgDisabled()) return changed;
    const bool dlaa = canRefreshDlaa() ? s.dlaa : dlss::configuredDlaa();
    if (dlss::configuredModel() == s.model && dlss::configuredDlaa() == dlaa) return changed;
    dlss::reconfigure(dlaa, s.model);
    return true;
}

[[maybe_unused]] void installRefresh() {
    wchar_t enabled[2]{};
    if (!build->refreshCall || !GetEnvironmentVariableW(L"QUIVER_LAB_RUN_DIR", nullptr, 0) ||
        GetEnvironmentVariableW(L"FIREFLY_LIVE_DLSS", enabled, 2) != 1 ||
        (enabled[0] != '1' && enabled[0] != '2')) return;
    auto* base = reinterpret_cast<BYTE*>(GetModuleHandleW(nullptr));
    auto* call = base + build->refreshCall;
    if (std::memcmp(call - 9, "\x48\x8b\xcb\x88\x83\x09\x58\x01\x00\xe8", 10) ||
        std::memcmp(call + 5, "\x84\xc0\x74\x2a\x48\x85\xff", 7) ||
        std::memcmp(call + 43, "\x48\x8b\xcb\xe8", 4)) return;
    const int64_t target = int64_t(build->refreshCall) + 5 + displacement(call + 1);
    if (target < 0 || target + 0x200 > build->imageSize ||
        std::memcmp(base + target, "\x48\x89\x5c\x24\x08\x48\x89\x6c\x24\x10\x48\x89\x74\x24\x18", 15)) return;
    refreshReturn = call + 5;
    auto status = MH_CreateHook(base + target, reinterpret_cast<void*>(&dirty), reinterpret_cast<void**>(&needsRefresh));
    if (status == MH_OK) status = MH_EnableHook(base + target);
    refreshHook = status == MH_OK;
    refreshDlaa = status == MH_OK && enabled[0] == '2';
    modLog("Graphics DLSS refresh hook: %s", MH_StatusToString(status));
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
        build = &b;
        return base + target;
    }
    modLog("Graphics snapshot unavailable: unrecognized executable or copy sequence (%lx, %lx)", timestamp, size);
    return nullptr;
}
}

bool available() { return observed.load(std::memory_order_relaxed); }
bool canRefreshDlss() { return refreshHook.load(); }
bool canRefreshDlaa() { return refreshDlaa.load(); }
bool nativeFgDisabled() { return first && noNativeFg.load(std::memory_order_relaxed); }

void init() {
    auto* copy = resolve();
    if (!copy) return;
    auto status = MH_Initialize();
    if (status == MH_OK || status == MH_ERROR_ALREADY_INITIALIZED)
        status = MH_CreateHook(copy, reinterpret_cast<void*>(&snapshot), reinterpret_cast<void**>(&original));
    if (status == MH_OK) status = MH_EnableHook(copy);
    modLog("Graphics snapshot hook: %s", MH_StatusToString(status));
#ifdef LATEST_DLSS
    if (first && status == MH_OK) installRefresh();
#endif
}
}
