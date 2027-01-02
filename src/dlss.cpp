#include "dlss.h"
#include "eyes.h"
#include "graphics.h"
#include "log.h"
#include "settings.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string_view>
#ifdef _WIN32
#include <windows.h>
#include <MinHook.h>
#include "ngx.h"
#include "dlss_motion.h"
#endif

namespace dlss {
namespace {
using U = uint32_t;
constexpr U dlaaMode = 6;
constexpr U superResolution = 0;
constexpr U generation = 1000;
#ifdef LATEST_DLSS
constexpr bool legacyDlaa = true;
#else
// The original Part I library (3.1.2) has no native DLAA mode.
constexpr bool legacyDlaa = false;
#endif

// Only the fields used by these two Streamline versions. Keep all other
// settings (HDR, exposure, callbacks, etc.) exactly as the game submitted.
struct Size { U width, height; bool operator==(const Size&) const = default; };
struct LegacyLimits { Size min, max; uint64_t bytes; void* next; };
struct LegacyOptimal { Size render; float sharpness; LegacyLimits* limits; };
struct LegacyOptions {
    U mode;
    Size output;
    std::byte rest[20];
    void* next{};
};
struct Header {
    void* next;
    U type, guidTail[3];
    uint64_t version;
};
struct Viewport { Header header; U id; };
struct Options {
    Header header;
    U mode;
    Size output;
    std::byte exposure[16];
    U presets[6];
    std::byte flags[4];
};
struct Optimal { Header header; Size render; float sharpness; Size min, max; };
struct FgOptions { Header header; U mode, count; std::byte rest[72]; };
struct FgState { Header header; uint64_t bytes; U status, minSize, presented, maxGenerated; };
static_assert(sizeof(Size) == 8 && sizeof(Header) == 32 && sizeof(Viewport) == 40);
static_assert(sizeof(LegacyOptions) == 40 && offsetof(LegacyOptions, next) == 32);
static_assert(sizeof(LegacyLimits) == 32 && offsetof(LegacyLimits, min) == 0 &&
              offsetof(LegacyLimits, max) == 8 && offsetof(LegacyLimits, next) == 24);
static_assert(sizeof(LegacyOptimal) == 24 && offsetof(LegacyOptimal, render) == 0 &&
              offsetof(LegacyOptimal, limits) == 16);
static_assert(sizeof(Optimal) == 64 && offsetof(Optimal, render) == 32 &&
              offsetof(Optimal, min) == 44 && offsetof(Optimal, max) == 52);
static_assert(offsetof(Options, presets) == 60 && sizeof(Options) == 88);
static_assert(sizeof(FgOptions) == 112 && offsetof(FgState, maxGenerated) == 52);

using LegacySettings = bool(*)(U, const void*, void*);
using LegacySet = bool(*)(U, const void*, U, U);
using LegacyFree = bool(*)(U, U);
using GetFunction = int(*)(U, const char*, void**);
using GetOptimal = int(*)(const Options*, Optimal*);
using SetOptions = int(*)(const Viewport*, const Options*);
using SetFg = int(*)(const Viewport*, const FgOptions*);
using GetFg = int(*)(const Viewport*, FgState*, const FgOptions*);
using Load = int(*)(U, bool);
using Shutdown = int(*)();

std::atomic<LegacySettings> queryLegacy;
std::atomic<LegacySet> submitLegacy;
std::atomic<LegacyFree> freeLegacy;
std::atomic<U> legacyViewport{UINT32_MAX};
std::atomic<GetFunction> lookup;
std::atomic<GetOptimal> query;
std::atomic<SetOptions> submit;
std::atomic<SetFg> submitFg;
std::atomic<GetFg> queryFg;
std::atomic<Load> loadFeature;
std::atomic<Shutdown> shutdown;
std::atomic<U> mode, presentSerial, evaluatedAt{UINT32_MAX - 16};
std::atomic<float> presentRatio;
std::atomic<int> requestedModel;

// The render resolution and legacy model change together on the engine's
// own reallocation path. Keep both values latched between transitions.
constexpr bool selectable(int value) {
    // Zero passes through the game's mode. The runtime's Ultra Quality slot
    // (5) is reserved and has no generally supported scaling ratio.
    return (value >= 0 && value <= 4) || value == int(dlaaMode);
}

constexpr bool percentage(int value) { return value == 33 || (value >= 50 && value <= 100); }
std::atomic<U>& selection() {
    static std::atomic<U> value{[] {
        settings::init();
        const auto s = settings::get();
        // A saved percentage waits for the first live, fixed DLSS
        // session. During startup no per-mode size limits exist yet.
        int choice = s.requestedMode();
        return (selectable(choice) ? U(choice) << 8 : 0u) | U(s.model);
    }()};
    return value;
}

bool active(U mode, Size size) {
    return mode >= 1 && mode <= dlaaMode && size.width && size.width <= 16384 &&
           size.height && size.height <= 16384;
}

// Query each supported mode once per output size, on the game's own
// settings thread. The game's final query restores the selected mode.
struct Range { Size ideal, min, max; };
struct Sizing {
    Size output{};
    bool legacy{};
    std::array<Range, 7> modes{};
};
std::mutex sizingMutex;
Sizing sizing;
// Part I can submit constants before asking for the new render size.
// Supply the validated mode at that point, but only report the scale
// once the game has actually queried it at this output resolution.
struct Custom {
    uint16_t width, height;
    uint8_t percent, mode;
    uint16_t confirmed;
};
static_assert(sizeof(Custom) == 8);
std::atomic<Custom> custom;
std::atomic<Size> confirmedExtent;

// Forget a suspended percentage, keeping both the user's settings and
// the model. The renderer can then request it once eligibility returns.
// A malformed final query also invalidates the probe results. Without
// this, conflicting answers could trigger another queue drain each frame.
void suspendCustom(bool invalidateRanges) {
    if (!custom.exchange(Custom{}).mode) return;
    if (invalidateRanges) {
        std::lock_guard lock(sizingMutex);
        sizing = {};
    }
    selection().fetch_and(255u);
}

template<class F> void inspect(Size output, bool legacy, F probe) {
    if (!graphics::canRefreshDlss()) return;
    {
        std::lock_guard lock(sizingMutex);
        if (sizing.output == output && sizing.legacy == legacy) return;
    }
    Sizing next{output, legacy};
    for (U m : {1u, 2u, 3u, 4u, dlaaMode}) {
        if (legacy && !legacyDlaa && m == dlaaMode) continue;
        const auto r = next.modes[m] = probe(m);
        modLog("DLSS range mode=%u output=%ux%u ideal=%ux%u min=%ux%u max=%ux%u", m,
               output.width, output.height, r.ideal.width, r.ideal.height,
               r.min.width, r.min.height, r.max.width, r.max.height);
    }
    std::lock_guard lock(sizingMutex);
    sizing = next;
}

bool allowed() {
    return graphics::canRefreshDlss() && graphics::fixedDlss() && graphics::nativeFgDisabled() &&
           !gameFrameGenerationEnabled() && stereoCompatible();
}

// The first game rounds its DLSS render targets to eight pixels, then
// clamps each dimension. Pick aligned values within both runtime bounds.
bool fits(Range r, Size output, int percent, Size& render, bool nativeQuality = false) {
    auto dimension = [percent, nativeQuality](U full, U ideal, U low, U high) -> U {
        if (!low || low > ideal || ideal > high || high > full) return 0;
        // Keep the exact native recommendations for the two endpoints.
        // For example, Ultra Performance can have min = max = 853.
        if (percent == 33) return std::abs(int(ideal * 3) - int(full)) <= 2 ? ideal : 0;
        if (percent == 100) return (nativeQuality ? high : ideal) == full ? full : 0;
        const U requested = (full * percent + 50) / 100;
        const U value = (requested + 4) & ~7u;
        if (value < low || value > high) return 0;
        return value;
    };
    render = {dimension(output.width, r.ideal.width, r.min.width, r.max.width),
              dimension(output.height, r.ideal.height, r.min.height, r.max.height)};
    return render.width && render.height;
}

Custom nearest(int percent, Size output = {}) {
    if (!percentage(percent) || !allowed()) return {};
    std::lock_guard lock(sizingMutex);
    if (sizing.output != output && output.width) return {};
    U chosen = 0;
    int distance = INT32_MAX;
    // An explicit 100% can use stock Part I's Quality mode only if
    // its reported maximum includes the full output on both axes.
    const bool nativeQuality = percent == 100 && sizing.legacy && !legacyDlaa;
    for (U m : {3u, 2u, 1u, 4u, dlaaMode}) {
        if (nativeQuality ? m != 3 : (percent == 100) != (m == dlaaMode)) continue;
        if ((percent == 33) != (m == 4)) continue;
        Size target{};
        const auto& r = sizing.modes[m];
        if (!fits(r, sizing.output, percent, target, nativeQuality)) continue;
        const int diff = std::abs(int(r.ideal.width) - int(target.width));
        if (diff < distance) { distance = diff; chosen = m; }
    }
    if (!chosen) return {};
    return {uint16_t(sizing.output.width), uint16_t(sizing.output.height), uint8_t(percent), uint8_t(chosen), 0};
}

U runtimeMode(Size output) {
    const int choice = configuredMode();
    if (!percentage(choice)) return U(choice);
    if (!allowed()) {
        suspendCustom(false);
        return 0;
    }
    const auto value = custom.load();
    if (value.percent != choice || output != Size{value.width, value.height}) return 0;
    return value.mode;
}

bool adjust(Custom selected, Range range, Size& render) {
    const Size output{selected.width, selected.height};
    Size target{};
    const auto s = settings::get();
    if (!fits(range, output, selected.percent, target, selected.mode == 3) ||
        !allowed() || s.dlaa || s.generationBlocksRefresh()) return false;
    render = target;
    confirmedExtent = target;
    selected.confirmed = 1;
    custom = selected;
    modLog("DLSS custom scale=%d mode=%u render=%ux%u output=%ux%u", selected.percent, selected.mode,
           target.width, target.height, output.width, output.height);
    return true;
}

constexpr bool selectableModel(int value) {
#ifdef LATEST_DLSS
    if (value == 1) return true; // Recommended, expanded before submission
#endif
    return value == 0 || (value >= 10 && value <= 13);
}

// Streamline's option order is DLAA, Quality, Balanced, Performance,
// Ultra Performance, Ultra Quality. Use the same order for legacy NGX.
constexpr std::array<U, 6> hints(int preset) {
    if (preset == 1) return {11, 11, 11, 13, 12, 11};
    std::array<U, 6> result{};
    result.fill(U(preset));
    return result;
}

int model(bool legacy) {
    int value = legacy ? configuredModel() : settings::get().model;
    if (!value || !selectableModel(value)) return 0;
#ifndef LATEST_DLSS
    if (legacy || value > 11) {
        static std::once_flag warning;
        std::call_once(warning, [] { modLog("DLSS preset requires the --latest-dlss build"); });
        return 0;
    }
#endif
    return value;
}

struct History {
    bool stereo{}, separate{};
    uint64_t previous[2]{UINT64_MAX, UINT64_MAX};
    uint64_t cut{UINT64_MAX};
    bool reset(eyes::Frame f, bool gameCut, bool dual) {
        if (!f.stereo) {
            const bool transition = stereo;
            *this = {};
            return transition || gameCut;
        }
        const bool entering = !stereo || separate != dual;
        stereo = true;
        separate = dual;
        if (!dual || f.eye > 1) return true;
        // A camera cut belongs to the whole pair, even when the engine
        // consumes its one-shot reset flag on the first eye.
        if (entering || ((f.reset || gameCut) && cut != f.pair)) {
            previous[0] = previous[1] = UINT64_MAX;
            cut = f.pair;
        }
        const auto last = previous[f.eye];
        previous[f.eye] = f.pair;
        return gameCut || f.reset || last == UINT64_MAX || last + 1 != f.pair;
    }
};
std::atomic<bool> independent;

#ifdef _WIN32
// Streamline invokes NGX synchronously inside the intercepted evaluation.
// Another worker may have advanced the renderer before the driver call.
thread_local eyes::Frame evaluationFrame;
thread_local bool haveEvaluationFrame;
// Both games own a single Streamline viewport. Preserve all resource tags,
// frame tokens and the game's parameter bindings across the call. The NGX
// feature handle owns the temporal history for each eye.
using Create = U(*)(void*, U, void*, void**);
using Evaluate = U(*)(void*, void*, void*, void*);
using Release = U(*)(void*);
Create createOriginal;
Evaluate evaluateOriginal;
Release releaseOriginal;
ngx::Api driver{};
bool legacyNgx{}, hookedHistory{};
constexpr const char* presetKeys[]{
    "DLSS.Hint.Render.Preset.DLAA", "DLSS.Hint.Render.Preset.Quality",
    "DLSS.Hint.Render.Preset.Balanced", "DLSS.Hint.Render.Preset.Performance",
    "DLSS.Hint.Render.Preset.UltraPerformance", "DLSS.Hint.Render.Preset.UltraQuality"
};

struct Feature {
    void *game{}, *right{};
    bool attempted{}, failed{};
    unsigned samples{};
    History history;
    static constexpr const char* numbers[]{
        "Width", "Height", "OutWidth", "OutHeight", "CreationNodeMask", "VisibilityNodeMask",
        presetKeys[0], presetKeys[1], presetKeys[2], presetKeys[3], presetKeys[4], presetKeys[5]
    };
    static constexpr const char* integers[]{
        "PerfQualityValue", "DLSS.Feature.Create.Flags", "DLSS.Enable.Output.Subrects", "FreeMemOnReleaseFeature"
    };
    U data[std::size(numbers)]{};
    int values[std::size(integers)]{};
    U validNumbers{}, validIntegers{};

    // Streamline reuses the parameter map immediately after creation.
    // Snapshot just the creation values, never its resource pointers.
    void remember(void* original, ngx::Params p) {
        game = original;
        for (unsigned i = 0; i < std::size(numbers); ++i)
            if (p.call<U>(12, numbers[i], &data[i]) == 1) validNumbers |= 1u << i;
        for (unsigned i = 0; i < std::size(integers); ++i)
            if (p.call<U>(11, integers[i], &values[i]) == 1) validIntegers |= 1u << i;
    }

    void prepare(void* list) {
        attempted = true;
        ngx::Params p;
        if ((validNumbers & 63) != 63 || (validIntegers & 3) != 3 ||
            !active(1, {data[0], data[1]}) || !active(1, {data[2], data[3]}) ||
            !list || driver.alloc(&p.object) != 1 || !p.object) {
            modLog("DLSS right-eye creation unavailable numbers=%#x integers=%#x", validNumbers, validIntegers);
            return;
        }
        for (unsigned i = 0; i < std::size(numbers); ++i)
            if (validNumbers & (1u << i)) p.number(numbers[i], data[i]);
        for (unsigned i = 0; i < std::size(integers); ++i)
            if (validIntegers & (1u << i)) p.integer(integers[i], values[i]);
        void* handle{};
        const U status = createOriginal(list, 1, p.object, &handle);
        driver.destroy(p.object);
        if (status == 1 && handle && handle != game) right = handle;
        modLog("DLSS eye features left=%p right=%p input=%ux%u output=%ux%u result=%#x",
               game, right, data[0], data[1], data[2], data[3], status);
    }
};
std::mutex featureMutex;
// A resize can create the replacement before releasing the previous
// feature. Avoid allocation on Streamline's recording thread.
std::array<Feature, 4> features{};

U release(void* handle) {
    void* right{};
    if (handle) {
        std::lock_guard lock(featureMutex);
        for (auto& entry : features) if (entry.game == handle) {
            right = entry.right;
            entry = Feature{};
            independent = false;
            break;
        }
    }
    // The engine drains GPU work before destroying its feature. Its
    // lifetime includes all uses of our handle on the same command lists.
    if (right) {
        auto result = releaseOriginal(right);
        modLog("DLSS right-eye release handle=%p result=%#x", right, result);
    }
    return releaseOriginal(handle);
}

bool pairTrace() {
    static const bool trace = [] {
        wchar_t v[2]{};
        return GetEnvironmentVariableW(L"QUIVER_PAIR_TRACE", v, 2) == 1 && v[0] == L'1';
    }();
    return trace;
}

U evaluate(void* list, void* handle, void* params, void* callback) {
    std::unique_lock lock(featureMutex);
    Feature* entry = nullptr;
    if (handle && params)
        for (auto& f : features) if (f.game == handle) { entry = &f; break; }
    if (!entry) {
        lock.unlock();
        return evaluateOriginal(list, handle, params, callback);
    }
    const auto f = haveEvaluationFrame ? evaluationFrame : eyes::render();
    haveEvaluationFrame = false;
    if (f.stereo && !entry->attempted) entry->prepare(list);
    const bool dual = entry->right && !entry->failed;
    void* selected = f.stereo && dual && f.eye == 1 ? entry->right : handle;
    ngx::Params p{params};
    const bool transition = entry->history.stereo && !f.stereo;
    int previous = 0;
    if (f.stereo || transition) p.call<U>(11, "Reset", &previous);
    const bool reset = entry->history.reset(f, previous != 0, dual);
    if (reset && !previous) p.integer("Reset", 1);
    U result;
    {
        motion::Override guide(p, list, f, reset || !dual);
        result = evaluateOriginal(list, selected, params, callback);
        guide.complete(result == 1);
        if (guide.applied) {
            static unsigned samples;
            if (motion::trace() || ++samples <= 3 || result != 1)
                modLog("DLSS motion frame=%llu pair=%llu corrected=1 result=%#x", f.number, f.pair, result);
        }
    }
    if (reset && !previous) p.integer("Reset", previous);
    if (result != 1 && f.stereo) entry->failed = true;
    independent = f.stereo && dual && !entry->failed;
    if (f.stereo && (pairTrace() || entry->samples++ < 12 || result != 1))
        modLog("DLSS history frame=%llu eye=%u pair=%llu reset=%u handle=%p twin=%u result=%#x",
               f.number, f.eye, f.pair, unsigned(reset), selected, unsigned(dual), result);
    return result;
}

U create(void* list, U feature, void* params, void** handle) {
    if (feature != 1 || !params) return createOriginal(list, feature, params, handle);
    const int preset = legacyNgx ? model(true) : model(false);
    // SL 1.4.7 predates DLSS preset fields. Only this version needs
    // explicit hints (and explicit clearing after disabling overrides).
    if (legacyNgx && (preset || requestedModel.load())) {
        const auto values = hints(preset);
        for (size_t i = 0; i < values.size(); ++i)
            ngx::Params{params}.number(presetKeys[i], values[i]);
    }
    const U result = createOriginal(list, feature, params, handle);
    if (result == 1 && legacyNgx) requestedModel = preset;
    if (result == 1 && hookedHistory && handle && *handle) {
        std::lock_guard lock(featureMutex);
        for (auto& entry : features) if (!entry.game) {
            entry.remember(*handle, {params});
            break;
        }
    }
    modLog("DLSS NGX creation preset=%d result=0x%x", preset, result);
    return result;
}

void hookNgx(bool legacy) {
    auto core = GetModuleHandleW(L"_nvngx.dll");
    if (!core) return;
    static std::once_flag once;
    std::call_once(once, [core, legacy] {
        legacyNgx = legacy;
        auto result = MH_Initialize();
        if (result != MH_OK && result != MH_ERROR_ALREADY_INITIALIZED) return;
        auto hook = [core](const char* name, auto replacement, auto& original) {
            auto fn = reinterpret_cast<void*>(GetProcAddress(core, name));
            if (!fn) return false;
            auto status = MH_CreateHook(fn, reinterpret_cast<void*>(replacement), reinterpret_cast<void**>(&original));
            if (status == MH_OK) status = MH_EnableHook(fn);
            return status == MH_OK;
        };
        hookedHistory = driver.resolve() &&
            hook("NVSDK_NGX_D3D12_ReleaseFeature", release, releaseOriginal) &&
            hook("NVSDK_NGX_D3D12_EvaluateFeature", evaluate, evaluateOriginal);
        const bool creation = hook("NVSDK_NGX_D3D12_CreateFeature", create, createOriginal);
        modLog("DLSS NGX creation hook=%d history hooks=%d", int(creation), int(hookedHistory));
    });
}
#else
void hookNgx(bool) {}
#endif

bool legacySettings(U feature, const void* data, void* out) {
    if (feature != superResolution || !data || !out) return queryLegacy(feature, data, out);
    auto options = *static_cast<const LegacyOptions*>(data);
    if (!active(options.mode, options.output) || options.next) {
        suspendCustom(true);
        return queryLegacy(feature, data, out);
    }
    inspect(options.output, true, [&](U m) -> Range {
        auto copy = options;
        copy.mode = m;
        LegacyLimits limits{};
        LegacyOptimal result{{}, 0, &limits};
        if (!queryLegacy(feature, &copy, &result)) return {};
        return {result.render, limits.min, limits.max};
    });
    const int choice = configuredMode();
    const auto selected = nearest(choice, options.output);
    if (selected.mode) options.mode = selected.mode;
    else {
        suspendCustom(false);
        if (choice && selectable(choice) && (legacyDlaa || choice != int(dlaaMode))) options.mode = U(choice);
    }
    hookNgx(true);
    bool ok = queryLegacy(feature, &options, out);
    if (selected.mode) {
        auto* result = static_cast<LegacyOptimal*>(out);
        auto* bounds = result->limits;
        if (!ok || !bounds || bounds->next || !adjust(selected,
                {result->render, bounds->min, bounds->max}, result->render)) {
            suspendCustom(true);
            return queryLegacy(feature, data, out);
        }
    }
    Size size{};
    if (ok) std::memcpy(&size, out, sizeof(size));
    static std::atomic<unsigned> calls;
    if (calls.fetch_add(1) < 12)
        modLog("DLSS optimal mode=%u input=%ux%u output=%ux%u ok=%d", options.mode, size.width,
               size.height, options.output.width, options.output.height, int(ok));
    return ok;
}

bool legacySet(U feature, const void* data, U frame, U viewport) {
    if (feature != superResolution || !data) return submitLegacy(feature, data, frame, viewport);
    auto options = *static_cast<const LegacyOptions*>(data);
    if (!active(options.mode, options.output) || options.next) {
        mode = 0;
        return submitLegacy(feature, data, frame, viewport);
    }
    if (U requested = runtimeMode(options.output); requested && (legacyDlaa || requested != dlaaMode))
        options.mode = requested;
    hookNgx(true);
    static std::atomic<U> lastMode;
    if (lastMode.exchange(options.mode) != options.mode)
        modLog("DLSS submit mode=%u output=%ux%u", options.mode, options.output.width, options.output.height);
    bool ok = submitLegacy(feature, &options, frame, viewport);
    if (ok) legacyViewport = viewport;
    mode = ok ? options.mode : 0;
    return ok;
}

bool releaseLegacy(U feature, U viewport) {
    bool ok = freeLegacy(feature, viewport);
    if (feature == superResolution)
        modLog("DLSS slFreeResources viewport=%u ok=%d", viewport, int(ok));
    if (feature == superResolution && ok && viewport == legacyViewport.load()) {
        legacyViewport = UINT32_MAX;
        mode = 0;
    }
    return ok;
}

// Jackson, Streamline 2.7.2. Only override known structures. Do not retain
// chained extension pointers owned by the caller across frames.
bool known(const Options* o) {
    return o && o->header.type == 0x6ac826e4 && o->header.version == 3 && !o->header.next;
}

void apply(Options& options, int preset) {
    if (!active(options.mode, options.output)) return;
    if (U requested = runtimeMode(options.output)) options.mode = requested;
    if (preset) {
        const auto values = hints(preset);
        std::copy(values.begin(), values.end(), options.presets);
    }
}

int optimal(const Options* data, Optimal* out) {
    if (!known(data) || !out) {
        suspendCustom(true);
        return query(data, out);
    }
    settings::init();
    hookNgx(false);
    Options options = *data;
    apply(options, model(false));
    const bool valid = active(options.mode, options.output) && out->header.type == 0xef1d0957 &&
                       out->header.version == 1 && !out->header.next;
    if (valid) inspect(options.output, false, [&](U m) -> Range {
        Options copy = options;
        copy.mode = m;
        Optimal result{};
        result.header = out->header;
        if (query(&copy, &result)) return {};
        return {result.render, result.min, result.max};
    });
    const int choice = configuredMode();
    const auto selected = valid ? nearest(choice, options.output) : Custom{};
    if (selected.mode) options.mode = selected.mode;
    else if (percentage(choice)) {
        suspendCustom(!valid);
        options.mode = data->mode;
    }
    int result = query(&options, out);
    if (selected.mode && (result || !adjust(selected,
            {out->render, out->min, out->max}, out->render))) {
        suspendCustom(true);
        options.mode = data->mode;
        return query(&options, out);
    }
    // Part II's Dynamic 60 can keep a 4K input after a switch from DLAA
    // to Quality. Lock an explicitly chosen preset to the final runtime
    // recommendation. The original query ranges remain available to
    // Game mode and to the separate custom-percentage path.
#ifdef MOD_ID
    if constexpr (std::string_view(MOD_ID) == "jackson")
#endif
    {
        if (!result && valid && choice >= 1 && choice <= 4 && options.mode == U(choice) &&
            out->min.width && out->min.height &&
            out->min.width <= out->render.width && out->render.width <= out->max.width &&
            out->min.height <= out->render.height && out->render.height <= out->max.height &&
            out->max.width <= options.output.width && out->max.height <= options.output.height)
            out->min = out->max = out->render;
    }
    // Part II's dynamic scaler may select 99% even with DLAA. Pin the
    // lower bound only for an explicit request and a verified native size.
    // Preserve the runtime's range when following the game's own mode.
    if (!result && valid && choice == int(dlaaMode) && options.mode == dlaaMode &&
        out->render == options.output && out->max == options.output &&
        active(dlaaMode, out->min) && out->min.width <= out->max.width &&
        out->min.height <= out->max.height && out->min != out->max) {
        static std::atomic<unsigned> locks;
        if (locks.fetch_add(1) < 8)
            modLog("DLAA minimum %ux%u locked to %ux%u", out->min.width, out->min.height,
                   out->max.width, out->max.height);
        out->min = out->max;
    }
    static std::atomic<unsigned> calls;
    if (!result && calls.fetch_add(1) < 12)
        modLog("DLSS optimal mode=%u input=%ux%u output=%ux%u", options.mode, out->render.width,
               out->render.height, options.output.width, options.output.height);
    return result;
}

template<class T> struct Current {
    std::mutex mutex;
    Viewport viewport{};
    T original{};
    int applied = -1;
    bool valid = false;
    void save(const Viewport* v, const T& o, int value) {
        valid = v && v->header.type == 0x171b6435 && v->header.version == 1 && !v->header.next && o.mode;
        if (valid) {
            viewport = *v;
            original = o;
            applied = value;
        }
    }
};
Current<Options> sr;
Current<FgOptions> fg;
std::atomic<U> maxGenerated;
std::atomic<bool> fgRequested;
// Keep the game's intended mode separate from the mode accepted by SL.
std::atomic<bool> fgAllowsStereo{true};

int permitted() {
    auto s = settings::get();
    // Jackson applies packing after the scene tags. A generated frame
    // made from those mono guides can alternate with a correctly packed
    // real frame. Resume the requested multiplier on returning to mono.
    if (s.prepareMfg || (s.enabled && s.separation > 0) || custom.load().mode) return 1;
    if (s.mfg >= 2 && U(s.mfg - 1) > maxGenerated) return 0;
    return s.mfg;
}

int setOptions(const Viewport* view, const Options* data) {
    std::lock_guard lock(sr.mutex);
    sr.valid = false;
    mode = 0;
    if (!known(data)) return submit(view, data);
    settings::init();
    hookNgx(false);
    Options options = *data;
    int preset = model(false);
    apply(options, preset);
    int result = submit(view, &options);
    if (result && preset && data->mode) {
        // Keep the mode matching the optimal-size query while retrying
        // with the application's original preset fields.
        modLog("DLSS preset=%d rejected result=%d, retrying game preset", preset, result);
        options = *data;
        apply(options, 0);
        result = submit(view, &options);
        if (!result) requestedModel = 0;
    } else if (!result) {
        requestedModel = preset;
    }
    if (preset != sr.applied && data->mode)
        modLog("DLSS submit mode=%u preset=%d output=%ux%u result=%d", options.mode, preset,
               options.output.width, options.output.height, result);
    mode = result ? 0 : options.mode;
    if (!result) sr.save(view, *data, preset);
    return result;
}

int getFg(const Viewport* view, FgState* state, const FgOptions* options) {
    std::lock_guard lock(fg.mutex);
    int result = queryFg(view, state, options);
    if (!result && state && state->header.type == 0xcc8ac8e1 && state->header.version >= 2) {
        U maximum = state->maxGenerated;
        if (maximum <= 5 && maxGenerated.exchange(maximum) != maximum)
            modLog("DLSS-G capability maxGenerated=%u status=%u", maximum, state->status);
    }
    return result;
}

int sendFg(const Viewport* view, const FgOptions& data, int multiplier) {
    FgOptions options = data;
    // Never enable FG unless the game already prepared Reflex, resource tags
    // and a compatible swap chain. Its temporary off transitions take priority.
    if (options.mode && multiplier == 1) options.mode = 0;
    if (options.mode && multiplier >= 2 && multiplier <= 6) {
        options.mode = 1;
        options.count = multiplier - 1;
    }
    if (options.mode) fgAllowsStereo = false;
    int result = submitFg(view, &options);
    if (fg.applied != multiplier && data.mode)
        modLog("DLSS-G requested=%d mode=%u generated=%u result=%d", multiplier, options.mode, options.count, result);
    if (result && (data.mode != options.mode || data.count != options.count)) {
        modLog("DLSS-G override rejected result=%d, retrying game options", result);
        // The game can continue in mono if SL rejected our off request.
        // Block packing before restoring the original active mode.
        fgAllowsStereo = false;
        return submitFg(view, &data);
    }
    fgAllowsStereo = !result && !options.mode;
    return result;
}

int setFg(const Viewport* view, const FgOptions* data) {
    std::lock_guard lock(fg.mutex);
    fg.valid = false;
    fgRequested = false;
    if (!data || data->header.type != 0xfac5f1cb || data->header.version != 3 || data->header.next) {
        fgAllowsStereo = false;
        return submitFg(view, data);
    }
    settings::init();
    int multiplier = permitted();
    int result = sendFg(view, *data, multiplier);
    if (!result) {
        fg.save(view, *data, multiplier);
        fgRequested = fg.valid;
    }
    return result;
}

// A plugin may be unloaded and later reacquired. Never replay its options
// from Present or Evaluate after the game has started tearing it down.
void forget(U feature) {
    if (feature == superResolution) {
        std::lock_guard lock(sr.mutex);
        sr.valid = false;
        mode = 0;
        requestedModel = 0;
        suspendCustom(false);
        std::lock_guard sizeLock(sizingMutex);
        sizing = {};
    } else if (feature == generation) {
        std::lock_guard lock(fg.mutex);
        fg.valid = false;
        fgRequested = false;
        maxGenerated = 0;
    }
}
int setLoaded(U feature, bool loaded) {
    if (!loaded) forget(feature);
    int result = loadFeature(feature, loaded);
    if (!result && !loaded && feature == generation) fgAllowsStereo = true;
    return result;
}
int shutDown() {
    forget(superResolution);
    forget(generation);
    int result = shutdown();
    if (!result) fgAllowsStereo = true;
    return result;
}

template<class T> void* bind(void* fn, std::atomic<T>& original, T hook) {
    if (fn && fn != reinterpret_cast<void*>(hook)) original.store(reinterpret_cast<T>(fn));
    return fn ? reinterpret_cast<void*>(hook) : nullptr;
}

int getFunction(U feature, const char* name, void** fn) {
    int result = lookup(feature, name, fn);
    if (result || !name || !fn || !*fn) return result;
    if (feature == superResolution) {
        if (!std::strcmp(name, "slDLSSGetOptimalSettings")) *fn = bind(*fn, query, optimal);
        if (!std::strcmp(name, "slDLSSSetOptions")) *fn = bind(*fn, submit, setOptions);
    } else if (feature == generation) {
        if (!std::strcmp(name, "slDLSSGGetState")) *fn = bind(*fn, queryFg, getFg);
        if (!std::strcmp(name, "slDLSSGSetOptions")) *fn = bind(*fn, submitFg, setFg);
    }
    return result;
}
} // namespace

void* wrap(const char* name, void* fn, bool legacy) {
    if (!name || !fn) return fn;
    if (legacy) {
        if (!std::strcmp(name, "slGetFeatureSettings")) return bind(fn, queryLegacy, legacySettings);
        if (!std::strcmp(name, "slSetFeatureConstants")) return bind(fn, submitLegacy, legacySet);
        if (!std::strcmp(name, "slFreeResources")) return bind(fn, freeLegacy, releaseLegacy);
    } else {
        if (!std::strcmp(name, "slGetFeatureFunction")) return bind(fn, lookup, getFunction);
        if (!std::strcmp(name, "slSetFeatureLoaded")) return bind(fn, loadFeature, setLoaded);
        if (!std::strcmp(name, "slShutdown")) return bind(fn, shutdown, shutDown);
    }
    return fn;
}

void reconfigureMode(int choice, int preset) {
    const auto selected = nearest(choice);
    if ((!selectable(choice) && !selected.mode) || !selectableModel(preset)) return;
    if (selected.mode) {
        const auto s = settings::get();
        if (s.dlaa || s.generationBlocksRefresh()) return;
    }
    custom = selected;
    selection() = (U(choice) << 8) | U(preset);
    modLog("DLSS engine reconfiguration mode=%d preset=%d", choice, preset);
}
void reconfigure(bool dlaa, int preset) {
    reconfigureMode(dlaa ? int(dlaaMode) : 0, preset);
}

bool freeLegacyResources() {
    U viewport = legacyViewport.load();
    if (viewport == UINT32_MAX) return true; // engine already released it
#ifdef _WIN32
    if (!freeLegacy.load()) {
        auto module = GetModuleHandleW(L"sl.interposer.dll");
        if (!module) return false;
        auto fn = reinterpret_cast<void*>(GetProcAddress(module, "slFreeResources"));
        if (!fn) return false;
        freeLegacy = reinterpret_cast<LegacyFree>(fn);
    }
#endif
    bool ok = freeLegacy.load() && releaseLegacy(superResolution, viewport);
    modLog("DLSS release before reconfiguration viewport=%u ok=%d", viewport, int(ok));
    return ok;
}
int configuredMode() { return int(selection().load() >> 8); }
bool supportsCustomScale(int percent) {
    return superResolutionActive() && !settings::get().generationBlocksRefresh() && nearest(percent).mode;
}
int appliedScale() {
    const auto value = custom.load();
    return value.confirmed && appliedMode() == value.mode ? value.percent : 0;
}
bool matchesCustomExtent(int percent, unsigned width, unsigned height) {
    return percentage(percent) && percent == appliedScale() && allowed() &&
           confirmedExtent.load() == Size{width, height};
}
bool configuredDlaa() { return configuredMode() == int(dlaaMode); }
int configuredModel() { return int(selection().load() & 255); }

bool superResolutionActive() {
    return mode.load() && presentSerial.load() - evaluatedAt.load() < 4 + maxFrameMultiplier();
}
int appliedMode() { return int(mode.load()); }
bool appliedDlaa() { return mode == dlaaMode; }
int appliedModel() { return requestedModel; }
float presentationRatio() { return superResolutionActive() ? presentRatio.load() : 0; }
bool gameFrameGenerationEnabled() { return fgRequested.load(); }
bool stereoCompatible() { return fgAllowsStereo.load(); }
bool independentHistory() { return independent.load(); }
bool resetHistory(bool gameCut, const eyes::Frame& frame) {
    static std::mutex lock;
    static History camera;
    std::lock_guard guard(lock);
    // Track camera continuity even when the first evaluation hasn't yet
    // created its second feature. Require reset while a handle is shared.
    return camera.reset(frame, gameCut, true) || (frame.stereo && !independent.load());
}

unsigned maxFrameMultiplier() {
    U maximum = maxGenerated.load();
    return maximum ? maximum + 1 : 0;
}

void beforeEvaluate(const eyes::Frame& frame) {
    evaluatedAt = presentSerial.load();
#ifdef _WIN32
    evaluationFrame = frame;
    haveEvaluationFrame = true;
    // An opt-in lab observation only. Ask the game's initialized driver
    // core, never load a feature DLL or start an alternative NGX session.
    static std::once_flag probe;
    std::call_once(probe, [] {
        wchar_t enabled[2]{};
        if (!GetEnvironmentVariableW(L"QUIVER_LAB_RUN_DIR", nullptr, 0) ||
            GetEnvironmentVariableW(L"FIREFLY_NGX_PROBE", enabled, 2) != 1 || enabled[0] != L'1') return;
        ngx::Api api{};
        ngx::Params caps{};
        if (!api.resolve() || api.caps(&caps.object) != 1 || !caps.object) {
            modLog("NGX probe: capability parameters unavailable");
            return;
        }
        int available = -1, result = 0;
        auto status = caps.call<UINT>(11, "DLSSNR.Available", &available);
        caps.call<UINT>(11, "DLSSNR.FeatureInitResult", &result);
        modLog("NGX probe: DLSSNR.Available=%d query=%#x init=%#x", available, status, unsigned(result));
        api.destroy(caps.object);
    });
#else
    (void)frame;
#endif
    if (!submit.load()) return;
    std::lock_guard lock(sr.mutex);
    if (!sr.valid) return;
    // Jackson polls slDLSSGGetState only at setup. Extra polls would consume
    // its counter. Count the lower DXGI Present calls per scene evaluation
    // over a short window instead, including calls from the SL worker.
    static U start, frames, windows;
    U serial = presentSerial.load();
    if (!frames) start = serial;
    if (frames == 30) {
        U calls = serial - start;
        presentRatio = calls && calls <= 6 * frames + 6 ? float(calls) / frames : 0.f;
        if (fgRequested && (++windows <= 3 || windows % 10 == 0))
            modLog("DLSS-G physical presents=%u evaluations=%u ratio=%.3f", calls, frames, presentRatio.load());
        start = serial;
        frames = 0;
    }
    ++frames;
    int preset = model(false);
    if (preset == sr.applied) return;
    Options options = sr.original;
    apply(options, preset);
    int result = submit(&sr.viewport, &options);
    modLog("DLSS live preset=%d result=%d", preset, result);
    if (!result) requestedModel = preset;
    sr.applied = preset;
}

void beforePresent() {
    ++presentSerial;
    if (!submitFg.load()) return;
    std::lock_guard lock(fg.mutex);
    if (!fg.valid) return;
    int multiplier = permitted();
    if (multiplier == fg.applied) return;
    sendFg(&fg.viewport, fg.original, multiplier);
    fg.applied = multiplier;
}
} // namespace dlss
