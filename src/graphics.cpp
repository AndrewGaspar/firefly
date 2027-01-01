// The renderer gets a new copy of display settings. Override that copy only.
// The game's menu, ScreenInfo writer, and save data retain the player's values.
#include <windows.h>
#include <MinHook.h>

#include <atomic>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string_view>

#include "graphics.h"
#include "jackson_scale.h"
#include "dlss.h"
#include "log.h"
#include "settings.h"

namespace graphics {
namespace {
constexpr bool first = std::string_view(MOD_ID) == "firefly";

struct Layout {
    DWORD timestamp, imageSize, copyCall;
    DWORD refreshCall = 0;
    DWORD renderPoll = 0, calculateCall = 0, enforce = 0, drain = 0;
};
// Regular and low-CPU-feature executables, respectively.
constexpr Layout builds[] = {
    {0x685bebe1, 0x8451000, 0x11c53a5, 0x11ca0c9}, {0x685bf099, 0x844b000, 0x11c77c9, 0x11cc4ed},
    {0x687df976, 0x9a68000, 0x02a1b00, 0, 0x19c05d0, 0x19fc714, 0x19ba200, 0x34f930},
    {0x687dfaa4, 0x9aa0000, 0x02a1b60, 0, 0x19e04f0, 0x1a1c684, 0x19da120, 0x34f970}
};
constexpr size_t effects = first ? 0x258 : 0x248;
constexpr size_t rendererSettings = first ? 0x13770 : 0x13548;

using Copy = BYTE* (*)(BYTE*, const BYTE*);
Copy original;
const BYTE* global;
const BYTE* returnSite;
std::atomic<bool> observed;
std::atomic<bool> fixedScale;
std::atomic<uint32_t> nativeFg{UINT32_MAX};
const Layout* build;
std::atomic<bool> refreshHook;
const BYTE* refreshReturn;
bool (*needsRefresh)(void*);
const BYTE* releaseReturn;
void (*releaseResources)();
thread_local bool refreshRequested;
thread_local int scaleBeforeDrain;

struct Effects {
    float chromatic, grain, dirt;
};

bool valid(float x) { return x >= 0 && x <= 1; }

uint32_t readWord(const BYTE* src, size_t offset) {
    uint32_t word;
    std::memcpy(&word, src + offset, sizeof word);
    return word;
}

BYTE* snapshot(BYTE* dst, const BYTE* src) {
    const void* caller = __builtin_return_address(0);
    BYTE* result = original(dst, src);
    // This same constructor is used to save and restore options in menus.
    // Accept only the renderer's copy, after the constructor has completed.
    if (caller != returnSite || src != global || result != dst || !dst || dst == src) return result;
    Effects current;
    std::memcpy(&current, dst + effects, sizeof current);
    if (!valid(current.chromatic) || !valid(current.grain) || !valid(current.dirt)) return result;
    // FrameGenerationMode in Part I and the NxApp mode in Part II.
    uint32_t mode;
    std::memcpy(&mode, src + (first ? 0xec : 0xf4), sizeof mode);
    if (nativeFg.exchange(mode, std::memory_order_relaxed) != mode)
        modLog("Graphics frame generation mode=%u", mode);
    if constexpr (first) {
        auto method = readWord(src, 0x118), quality = readWord(src, 0x108);
        bool fixed = method == 2 && quality <= 3;
        if (fixedScale.exchange(fixed) != fixed || !observed.load())
            modLog("Graphics scaling method=%u quality=%u fixed=%d", method, quality, fixed);
    }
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

bool waitingForScale(const settings::Settings& s) {
    const int percent = s.requestedMode();
    return percent >= 33 && (GetTickCount64() < s.scaleReadyAt || !fixedDlss() ||
                             !dlss::supportsCustomScale(percent));
}

// Part I asks this once per frame. A positive result sends it through
// its own wait, queue drain, Streamline release and reallocation sequence.
// Never initiate resource teardown on the presentation or SDK thread.
bool dirty(void* frame) {
    bool changed = needsRefresh(frame);
    if (__builtin_return_address(0) != refreshReturn) return changed;
    refreshRequested = false;
    if (!frame || !dlss::superResolutionActive())
        return changed;
    const auto s = settings::get();
    if (dlss::configuredModel() == s.model && dlss::configuredMode() == s.requestedMode()) return changed;
    if (s.generationBlocksRefresh() || !nativeFgDisabled() || waitingForScale(s)) return changed;
    scaleBeforeDrain = s.requestedMode();
    refreshRequested = true;
    return true;
}

// Wait until the game's own queue drain and Streamline release complete.
// Changing the mode earlier could affect the preceding frame's evaluation.
void released() {
    releaseResources();
    if (__builtin_return_address(0) != releaseReturn || !refreshRequested) return;
    refreshRequested = false;
    auto s = settings::get();
    // Releasing the old DLSS session clears the activity marker. Reuse
    // the request checked before the drain if it is still current.
    if (s.generationBlocksRefresh() || !nativeFgDisabled() || s.requestedMode() != scaleBeforeDrain ||
        (scaleBeforeDrain >= 33 && !fixedDlss())) return;
    if (s.model != dlss::configuredModel() && !dlss::freeLegacyResources())
        modLog("Graphics DLSS preset will wait for the next NGX creation");
    dlss::reconfigureMode(s.requestedMode(), s.model);
}

void installRefresh() {
    if (!build->refreshCall) return;
    auto* base = reinterpret_cast<BYTE*>(GetModuleHandleW(nullptr));
    auto* call = base + build->refreshCall;
    if (std::memcmp(call - 9, "\x48\x8b\xcb\x88\x83\x09\x58\x01\x00\xe8", 10) ||
        std::memcmp(call + 5, "\x84\xc0\x74\x2a\x48\x85\xff", 7) ||
        std::memcmp(call + 43, "\x48\x8b\xcb\xe8", 4)) return;
    const int64_t update = int64_t(build->refreshCall) + 51 + displacement(call + 47);
    if (update < 0 || update + 0x100 > build->imageSize) return;
    auto* release = base + update + 0x57;
    if (*release != 0xe8 || std::memcmp(release + 5, "\x4d\x8b\x86\x0c\x58\x01\x00", 7)) return;
    const int64_t fn = update + 0x57 + 5 + displacement(release + 1);
    if (fn < 0 || fn + 0x30 > build->imageSize ||
        std::memcmp(base + fn, "\x48\x83\xec\x28\xe8", 5) ||
        std::memcmp(base + fn + 19, "\x02\x74\x0a\x33\xd2\x33\xc9\xff\x15", 9)) return;
    const int64_t target = int64_t(build->refreshCall) + 5 + displacement(call + 1);
    if (target < 0 || target + 0x200 > build->imageSize ||
        std::memcmp(base + target, "\x48\x89\x5c\x24\x08\x48\x89\x6c\x24\x10\x48\x89\x74\x24\x18", 15)) return;
    refreshReturn = call + 5;
    releaseReturn = release + 5;
    auto status = MH_CreateHook(base + fn, reinterpret_cast<void*>(&released), reinterpret_cast<void**>(&releaseResources));
    if (status == MH_OK) status = MH_EnableHook(base + fn);
    if (status == MH_OK)
        status = MH_CreateHook(base + target, reinterpret_cast<void*>(&dirty), reinterpret_cast<void**>(&needsRefresh));
    if (status == MH_OK) status = MH_EnableHook(base + target);
    refreshHook = status == MH_OK;
    modLog("Graphics DLSS refresh hook: %s", MH_StatusToString(status));
}

// Part II's render thread checks for display changes separately from the
// menu's save path. Submit an unchanged copy of the current configuration
// here. Only the optimal DLSS resolution and resize decision are overridden.
using DisplayCall = bool (*)(BYTE*, const BYTE*);
void (*pollDisplay)(BYTE*, bool);
bool (*enforceDisplay)(BYTE*);
using Drain = void (*)(const BYTE*, const BYTE*);
Drain drain;
thread_local BYTE* refreshApp;
DisplayCall applyDisplay, calculate;
const BYTE* calculateReturn;
std::atomic<int> requestedScale{-1};

void observeDisplay(const BYTE* display) {
    // Sample the settings the renderer receives, never a menu draft.
    const auto method = readWord(display, 0x114), quality = readWord(display, 0x118);
    const auto target = readWord(display, 0x50);
    const bool fixed = method == 1 && quality <= 4 && !target;
    static std::atomic<bool> checked;
    const bool initial = !checked.exchange(true, std::memory_order_relaxed);
    if (fixedScale.exchange(fixed) != fixed || initial)
        modLog("Graphics scaling method=%u quality=%u target=%u fixed=%d", method, quality, target, fixed);
}

bool calculateSize(BYTE* context, const BYTE* config) {
    if (__builtin_return_address(0) != calculateReturn || !config)
        return calculate(context, config);
    // Native changes to dynamic resolution can reach the size calculation
    // before the next render poll. Withdraw our custom size immediately.
    observeDisplay(config);
    int value = requestedScale.exchange(-1);
    const auto s = settings::get();
    if (value < 0 || value != s.requestedMode() || s.generationBlocksRefresh() ||
        !nativeFgDisabled() || dlss::gameFrameGenerationEnabled() ||
        (value >= 33 && !fixedDlss())) return calculate(context, config);
    dlss::reconfigureMode(value, s.model);
    calculate(context, config);
    return true;
}

void renderPoll(BYTE* app, bool wait) {
    if (!wait || app != refreshApp || requestedScale.load() < 0) {
        pollDisplay(app, wait);
        return;
    }
    // Our own synchronous request has no pending menu event to wait on.
    alignas(32) BYTE config[0x164];
    std::memcpy(config, app + 0x7a8, sizeof config);
    bool ok = applyDisplay(app, config);
    modLog("Graphics display reconfiguration result=%d mode=%d", int(ok), dlss::configuredMode());
}

bool enforce(BYTE* app) {
    bool changed = enforceDisplay(app);
    observeDisplay(app + 0x7a8);
    if (!canRefreshDlss() || changed || app[0xad2] || app[0xad3] ||
        !dlss::superResolutionActive() || refreshApp) return changed;
    Drain installed;
    std::memcpy(&installed, app + 0xad8, sizeof installed);
    if (installed != drain) return changed;
    static std::once_flag seen;
    std::call_once(seen, [] { modLog("Graphics render thread polling display settings"); });
    auto s = settings::get();
    if (s.requestedMode() == dlss::configuredMode() || s.generationBlocksRefresh() || !nativeFgDisabled() ||
        dlss::gameFrameGenerationEnabled() || waitingForScale(s))
        return changed;
    // The native callback waits for the preceding frame before calling
    // pollDisplay synchronously. Keep menu event handles and persistence
    // untouched by dispatching through that callback on the engine thread.
    alignas(32) BYTE config[0x164];
    std::memcpy(config, app + 0x7a8, sizeof config);
    refreshApp = app;
    requestedScale = s.requestedMode();
    drain(config, nullptr);
    refreshApp = nullptr;
    if (requestedScale.exchange(-1) >= 0) refreshHook = false;
    return changed;
}

// The renderer independently applies its dynamic resolution on every
// update. Leave the native controller running, but ignore its result
// in the two branches that choose the render frame size for DLSS.
bool (*dynamicEnabled)(BYTE*);
const BYTE* dynamicReturn;

bool frameDynamic(BYTE* controller) {
    const void* site = __builtin_return_address(0);
    bool active = dynamicEnabled(controller);
    if (!active || (site != dynamicReturn && site != dynamicReturn + 0x31)) return active;
    const int mode = dlss::configuredMode();
    const auto method = readWord(global, 0x104);
    const bool fixed = overrideDynamicScale(mode, method);
    static std::atomic<int> last{-1};
    const int effective = fixed ? mode : 0;
    if (last.exchange(effective) != effective)
        modLog("Graphics renderer DLSS override=%d DRS target=%u method=%u", effective,
               readWord(global, 0xfb0), method);
    return !fixed;
}

void installRendererDisplay(BYTE* base) {
    auto* call = base + (build == &builds[2] ? 0x2a7658 : 0x2a76e8);
    auto* other = call + 0x31;
    const int64_t target = call - base + 5 + displacement(call + 1);
    if (*call != 0xe8 || *other != 0xe8 || target < 0 || target + 11 > build->imageSize ||
        other - base + 5 + displacement(other + 1) != target ||
        std::memcmp(call + 5, "\x84\xc0\x88\x86\x62\x5e\x01\x00", 8) ||
        std::memcmp(other - 11, "\x83\x3d", 2) ||
        other - 4 + displacement(other - 9) != global + 0x104 ||
        std::memcmp(base + target, "\x83\xb9\x68\x02\x0b\x00\x00\x0f\x95\xc0\xc3", 11)) return;
    dynamicReturn = call + 5;
    auto status = MH_CreateHook(base + target, reinterpret_cast<void*>(&frameDynamic),
                                reinterpret_cast<void**>(&dynamicEnabled));
    if (status == MH_OK) status = MH_EnableHook(base + target);
    modLog("Graphics renderer scale hook: %s", MH_StatusToString(status));
}

void installJacksonRefresh() {
    if (!build->renderPoll) return;
    auto* base = reinterpret_cast<BYTE*>(GetModuleHandleW(nullptr));
    auto* poll = base + build->renderPoll;
    auto* call = base + build->calculateCall;
    auto* check = base + build->enforce;
    auto* callback = base + build->drain;
    if (std::memcmp(check, "\x40\x53\x48\x81\xec\xd0\x01\x00\x00", 9) ||
        std::memcmp(check + 33, "\xff\x90\x20\x01\x00\x00\x84\xc0", 8) ||
        std::memcmp(callback, "\x48\x89\x5c\x24\x10\x57\x48\x83\xec\x30\x48\x8b\xf9", 13) ||
        std::memcmp(callback + 80, "\x48\x8b\x08\x4c\x8b\x81\x08\x01\x00\x00\xb2\x01\x48\x8b\xc8\x41\xff\xd0", 18)) return;
    drain = reinterpret_cast<Drain>(callback);
    if (std::memcmp(poll, "\x40\x53\x48\x81\xec\xd0\x01\x00\x00", 9) ||
        std::memcmp(poll + 30, "\x48\x8b\x89\xe8\x06\x00\x00\x84\xd2", 9) ||
        std::memcmp(poll + 0xd6, "\x48\x8d\x93\x0c\x09\x00\x00", 7) || poll[0xf8] != 0xe8 ||
        std::memcmp(call - 6, "\x48\x8b\xd5\x49\x8b\xcf\xe8", 7) ||
        std::memcmp(call + 5, "\x84\xc0\x41\x0f\xb6\xdd", 6)) return;
    int64_t apply = int64_t(build->renderPoll) + 0xfd + displacement(poll + 0xf9);
    int64_t calc = int64_t(build->calculateCall) + 5 + displacement(call + 1);
    if (apply < 0 || apply + 0x600 > build->imageSize || calc < 0 || calc + 0x600 > build->imageSize ||
        std::memcmp(base + apply + 0x32, "\x48\x8d\x99\xa8\x07\x00\x00\xc6\x81\xd3\x0a\x00\x00\x01", 14) ||
        std::memcmp(base + calc, "\x48\x89\x5c\x24\x18\x55\x56\x57\x41\x54\x41\x55\x41\x56\x41\x57", 16)) return;
    calculateReturn = call + 5;
    applyDisplay = reinterpret_cast<DisplayCall>(base + apply);
    auto status = MH_CreateHook(base + calc, reinterpret_cast<void*>(&calculateSize), reinterpret_cast<void**>(&calculate));
    if (status == MH_OK) status = MH_EnableHook(base + calc);
    if (status == MH_OK)
        status = MH_CreateHook(poll, reinterpret_cast<void*>(&renderPoll), reinterpret_cast<void**>(&pollDisplay));
    if (status == MH_OK) status = MH_EnableHook(poll);
    if (status == MH_OK)
        status = MH_CreateHook(check, reinterpret_cast<void*>(&enforce), reinterpret_cast<void**>(&enforceDisplay));
    if (status == MH_OK) status = MH_EnableHook(check);
    refreshHook = status == MH_OK;
    modLog("Graphics render poll hook: %s", MH_StatusToString(status));
    if (status == MH_OK) installRendererDisplay(base);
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
bool fixedDlss() { return fixedScale.load(); }
bool canRefreshDlss() { return refreshHook.load(); }
bool nativeFgDisabled() { return nativeFg.load(std::memory_order_relaxed) == 0; }
bool fsrFrameGeneration() {
    const auto mode = nativeFg.load(std::memory_order_relaxed);
    // NxApp uses 1 for FSR and 2 for DLSS-G. Part I has only FSR.
    return first ? mode != 0 && mode != UINT32_MAX : mode == 1;
}

void init() {
    auto* copy = resolve();
    if (!copy) return;
    auto status = MH_Initialize();
    if (status == MH_OK || status == MH_ERROR_ALREADY_INITIALIZED)
        status = MH_CreateHook(copy, reinterpret_cast<void*>(&snapshot), reinterpret_cast<void**>(&original));
    if (status == MH_OK) status = MH_EnableHook(copy);
    modLog("Graphics snapshot hook: %s", MH_StatusToString(status));
    if (first && status == MH_OK) installRefresh();
    if (!first && status == MH_OK) installJacksonRefresh();
}
}
