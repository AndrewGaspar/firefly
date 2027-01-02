// Native host test. Route calls through the same entry points the proxy wraps.
#include "../src/dlss.cpp"
#include "../src/jackson_scale.h"
#include <cassert>
#ifdef _WIN32
#include <map>
#include <string>
#endif

namespace eyes {
Frame current{};
Frame render() { return current; }
}

namespace settings {
Settings config;
void init() {}
Settings get() { return config; }
}
namespace graphics {
bool fixed = true, nativeOff = true, refresh = true;
bool canRefreshDlss() { return refresh; }
bool fixedDlss() { return fixed; }
bool nativeFgDisabled() { return nativeOff; }
}
void modLog(const char*, ...) {}

using namespace dlss;
namespace {
Options observed{};
FgOptions generated{};
unsigned calls, fgCalls, oldMode, optimalMode;
bool reject, rejectOff, brokenLimits;
int send(const Viewport*, const Options* o) {
    observed = *o;
    ++calls;
    return reject && o->presets[0] == 11 ? 1 : 0;
}
int set(const Viewport*, const FgOptions* o) {
    generated = *o;
    ++fgCalls;
    return (reject && o->count == 3) || (rejectOff && !o->mode);
}
int loadTest(U, bool) { return 0; }
int endTest() { return 0; }
int sizeQuery(const Options* o, Optimal* answer) {
    optimalMode = o->mode;
    const U ratios[] = {0, 50, 58, 67, 33, 0, 100};
    assert(o->mode < 7);
    answer->render = {o->output.width * ratios[o->mode] / 100, o->output.height * ratios[o->mode] / 100};
    answer->min = {o->output.width / 2, o->output.height / 2};
    answer->max = o->output;
    if (o->mode == 4)
        answer->min = answer->max = answer->render = {o->output.width / 3, o->output.height / 3};
    if (brokenLimits) answer->max = {};
    return 0;
}
bool legacySize(U, const void* o, void* answer) {
    const auto& options = *static_cast<const LegacyOptions*>(o);
    auto* out = static_cast<LegacyOptimal*>(answer);
    Options copy{};
    copy.output = options.output;
    copy.mode = options.mode;
    Optimal test{};
    sizeQuery(&copy, &test);
    out->render = test.render;
    if (out->limits) {
        out->limits->min = test.min;
        out->limits->max = test.max;
    }
    return true;
}
int get(const Viewport*, FgState* state, const FgOptions*) {
    state->maxGenerated = 3;
    return 0;
}
int testLookup(U, const char* name, void** out) {
    if (!std::strcmp(name, "slDLSSSetOptions")) *out = reinterpret_cast<void*>(send);
    else if (!std::strcmp(name, "slDLSSGetOptimalSettings")) *out = reinterpret_cast<void*>(sizeQuery);
    else if (!std::strcmp(name, "slDLSSGSetOptions")) *out = reinterpret_cast<void*>(set);
    else if (!std::strcmp(name, "slDLSSGGetState")) *out = reinterpret_cast<void*>(get);
    else return -1;
    return 0;
}
bool oldSubmit(U, const void* o, U, U) {
    oldMode = static_cast<const LegacyOptions*>(o)->mode;
    return true;
}
unsigned releases;
bool oldFree(U feature, U viewport) {
    ++releases;
    return feature == 0 && viewport == 0;
}

#ifdef _WIN32
// Simulate the parameter ABI without a GPU, NVIDIA DLL or game process.
struct FakeParameters {
    void** table;
    std::map<std::string, int> values;
    std::map<std::string, void*> resources;
    static void bind(void* p, const char* key, void* value) {
        static_cast<FakeParameters*>(p)->resources[key] = value;
    }
    static U resource(void* p, const char* key, void** value) {
        auto& map = static_cast<FakeParameters*>(p)->resources;
        if (!map.count(key)) return 0;
        *value = map.at(key);
        return 1;
    }
    static void put(void* p, const char* key, int value) {
        static_cast<FakeParameters*>(p)->values[key] = value;
    }
    static U query(void* p, const char* key, int* value) {
        auto& map = static_cast<FakeParameters*>(p)->values;
        if (!map.count(key)) return 0;
        *value = map.at(key);
        return 1;
    }
    static void putUnsigned(void* p, const char* key, U value) { put(p, key, int(value)); }
    static U queryUnsigned(void* p, const char* key, U* value) {
        int data{};
        U result = query(p, key, &data);
        *value = U(data);
        return result;
    }
    FakeParameters() {
        static void* entries[]{reinterpret_cast<void*>(bind), nullptr, nullptr, reinterpret_cast<void*>(put),
            reinterpret_cast<void*>(putUnsigned), nullptr, nullptr, nullptr, reinterpret_cast<void*>(resource), nullptr,
            nullptr, reinterpret_cast<void*>(query), reinterpret_cast<void*>(queryUnsigned)};
        table = entries;
    }
};

void motionOverrides() {
    FakeParameters params;
    static int mv, depth, out, recorded, list;
    params.resources = {{"MotionVectors", &mv}, {"Depth", &depth}};
    params.values = {{"DLSS.Render.Subrect.Dimensions.Width", 1280}, {"DLSS.Render.Subrect.Dimensions.Height", 720}};
    const auto original = params.resources;
    const eyes::Frame frame{13, 7, 1, true};
    const motion::Input input{13, frame, reinterpret_cast<ID3D12Resource*>(&depth),
                              reinterpret_cast<ID3D12Resource*>(&mv), 1280, 720,
        [](UINT64 token, ID3D12GraphicsCommandList* command) {
            assert(static_cast<void*>(command) == &list);
            ++recorded;
            return token == 13 ? reinterpret_cast<ID3D12Resource*>(&out) : nullptr;
        }};
    auto attempt = [&](motion::Input tag, eyes::Frame eye, bool reset, bool expected) {
        motion::Scope scope(tag);
        auto simulateFailure = [&]() {
            motion::Override guard({&params}, &list, eye, reset);
            assert(guard.applied == expected);
            assert(params.resources["MotionVectors"] == (expected ? &out : &mv));
            return false;
        };
        assert(!simulateFailure());
        assert(params.resources == original);
        motion::Override duplicate({&params}, &list, eye, reset);
        assert(!duplicate.applied && !motion::current);
    };
    { motion::Scope skipped(input); }
    assert(!motion::current);
    attempt(input, frame, false, true);
    attempt(input, frame, true, false);
    attempt(input, {12, 7, 0, true}, false, false);
    attempt(input, {15, 8, 1, true}, false, false);
    attempt(input, {}, false, false);
    auto changed = frame;
    changed.previousHeadScale = 1.05f;
    attempt(input, changed, false, false);
    auto tag = input;
    tag.width = 1200;
    attempt(tag, frame, false, false);
    tag = input;
    tag.depth = input.vectors;
    attempt(tag, frame, false, false);
    tag = input;
    tag.vectors = input.depth;
    attempt(tag, frame, false, false);
    assert(recorded == 1);
    tag = input;
    tag.token = 12;
    attempt(tag, frame, false, false);
    assert(recorded == 2 && !motion::current);

    // A successful eye outside a scoped call must not arm the next pair.
    static unsigned receipts{};
    auto right = input;
    right.confirm = [](UINT64 token, ID3D12GraphicsCommandList* l, const eyes::Frame& f) {
        assert(static_cast<void*>(l) == &list && token == f.number);
        ++receipts;
    };
    auto left = right;
    left.eye.eye = 0;
    left.token = left.eye.number = 12;
    left.record = nullptr;
    for (auto sample : {left, right}) {
        receipts = 0;
        {
            motion::Override noScope({&params}, &list, sample.eye, false);
            noScope.complete(true);
        }
        auto evaluate = [&](const motion::Input& tag, bool reset, bool success,
                            const char* changed = nullptr) {
            motion::Scope scope(tag);
            {
                motion::Override guide({&params}, &list, sample.eye, reset);
                if (changed) params.resources[changed] = &list;
                guide.complete(success);
                guide.complete(true); // cannot convert failure to success
            }
            params.resources = original;
            motion::Override duplicate({&params}, &list, sample.eye, false);
            duplicate.complete(true);
        };
        evaluate({}, false, true);
        evaluate(sample, true, true);
        evaluate(sample, false, false);
        evaluate(sample, false, true, "MotionVectors");
        evaluate(sample, false, true, "Depth");
        auto stale = sample;
        ++stale.eye.pair;
        evaluate(stale, false, true);
        stale = sample;
        stale.token = 0;
        evaluate(stale, false, true);
        stale = sample;
        stale.depth = sample.vectors;
        evaluate(stale, false, true);
        stale = sample;
        stale.height++;
        evaluate(stale, false, true);
        stale = sample;
        stale.record = sample.eye.eye ? nullptr : input.record;
        evaluate(stale, false, true);
        assert(!receipts);
        evaluate(sample, false, true);
        assert(receipts == 1);
    }
}

void eyeFeatures() {
    static FakeParameters params;
    params.values = {{"Width", 1280}, {"Height", 720}, {"OutWidth", 1920}, {"OutHeight", 1080},
                     {"CreationNodeMask", 1}, {"VisibilityNodeMask", 1}, {"PerfQualityValue", 2},
                     {"DLSS.Feature.Create.Flags", 5}, {presetKeys[1], 11}};
    static const auto original = params.values;
    static int game, right, creates, destroys;
    static void* selected;
    static bool reset;
    hookedHistory = true;
    driver.alloc = [](void** out) -> U { *out = new FakeParameters; return 1; };
    driver.destroy = [](void* p) -> U { delete static_cast<FakeParameters*>(p); return 1; };
    createOriginal = [](void*, U feature, void* p, void** handle) -> U {
        assert(feature == 1);
        if (p != &params) assert(static_cast<FakeParameters*>(p)->values == original);
        ++creates;
        *handle = p == &params ? &game : &right;
        return 1;
    };
    evaluateOriginal = [](void*, void* handle, void* p, void*) -> U {
        selected = handle;
        reset = ngx::Params{p}.available("Reset") != 0;
        return 1;
    };
    releaseOriginal = [](void* handle) -> U {
        assert(handle == (destroys ? &game : &right));
        ++destroys;
        return 1;
    };
    void* handle{};
    assert(create(&game, 1, &params, &handle) == 1 && handle == &game);
    params.values.clear(); // Streamline reuses the map after feature creation.
    auto run = [&](eyes::Frame frame, void* expected, bool shouldReset) {
        beforeEvaluate(frame);
        eyes::current = {}; // renderer already advanced during evaluation
        assert(evaluate(&game, handle, &params, nullptr) == 1);
        assert(selected == expected && reset == shouldReset && !params.values["Reset"]);
    };
    run({}, &game, false);
    assert(creates == 1 && !independentHistory());
    for (unsigned i = 0; i < 6; ++i)
        run({i, i / 2, i % 2, true, i == 4}, i % 2 ? &right : &game, i < 2 || i >= 4);
    assert(creates == 2 && independentHistory());
    run({}, &game, true);
    run({}, &game, false);
    assert(release(handle) == 1 && destroys == 2);

    // Missing creation keys must never manufacture a second context.
    assert(create(&game, 1, &params, &handle) == 1);
    for (unsigned i = 0; i < 6; ++i) run({i, i / 2, i % 2, true}, &game, true);
    assert(!independentHistory() && creates == 3);
    assert(release(handle) == 1 && destroys == 3);
}
#endif
}

int main(int argc, char**) {
    // The per-frame policy must follow every live selection, including
    // Game → Quality from a cold launch and restoration in the other direction.
    for (int mode : {0, 3, 6, 3, 0, 1, 2, 4, 5, 33, 50, 100}) {
        for (unsigned method : {0u, 1u, 2u, 3u, 99u}) {
            bool named = mode == 1 || mode == 2 || mode == 3 || mode == 4;
            assert(graphics::overrideDynamicScale(mode, method) == (method == 2 && named));
        }
    }
#ifdef _WIN32
    motionOverrides();
    eyeFeatures();
#endif
    // A shared history must reset every eye. Independent histories
    // survive a normal pair advance, but neither eye can cross a cut.
    auto& scene = eyes::current;
    assert(!resetHistory() && resetHistory(true) && !resetHistory());
    scene.stereo = true;
    for (unsigned frame = 0; frame < 6; ++frame) {
        scene.eye = frame % 2;
        scene.pair = frame / 2;
        assert(resetHistory());
    }
    independent = true;
    for (uint64_t pair = 3; pair < 10; ++pair) {
        scene.pair = pair;
        // A continuously changing tracked projection keeps both histories.
        scene.headX = .01f * (float(pair) - 6.f);
        scene.headY = -.5f * scene.headX;
        scene.previousHeadScale = scene.headScale;
        scene.headScale = 1.f + scene.headX;
        for (scene.eye = 0; scene.eye < 2; ++scene.eye) {
            scene.reset = pair == 7 && !scene.eye;
            assert(resetHistory(pair == 5 && !scene.eye) == (pair == 5 || pair == 7));
        }
    }
    scene.pair = 11;
    scene.eye = 0;
    assert(resetHistory());
    scene.eye = 1;
    assert(resetHistory());
    scene = {};
    assert(resetHistory() && !resetHistory());
    independent = false;
    settings::config.dlaa = argc > 1;
    settings::config.scale = 75;
    assert(configuredMode() == (settings::config.dlaa ? 6 : 0));
    assert(!appliedScale() && !supportsCustomScale(75));
    settings::config.scale = 0;
    const U expected = settings::config.dlaa ? 6 : 3;
    auto old = reinterpret_cast<LegacySet>(wrap("slSetFeatureConstants",
                                               reinterpret_cast<void*>(oldSubmit), true));
    LegacyOptions legacy{3, {1920,1080}, {}};
    auto legacyExpected = [](U wanted) { return !legacyDlaa && wanted == 6 ? 3u : wanted; };
    assert(old(0, &legacy, 5, 0) && oldMode == legacyExpected(expected) && legacy.mode == 3);
    assert(old(1, &legacy, 5, 0) && oldMode == 3);
    legacy.mode = 0;
    assert(old(0, &legacy, 5, 0) && !oldMode);

    auto resolve = reinterpret_cast<GetFunction>(wrap("slGetFeatureFunction",
                                                      reinterpret_cast<void*>(testLookup), false));
    void* fn{};
    assert(resolve(0, "unknown", &fn) == -1 && !fn);
    assert(resolve(0, "slDLSSSetOptions", &fn) == 0);
    auto setSR = reinterpret_cast<SetOptions>(fn);
    Viewport v{{nullptr, 0x171b6435, {}, 1}, 2};
    Options o{{nullptr, 0x6ac826e4, {}, 3}, 3, {1920,1080}, {}, {1,2,3,4,5,6}, {}};
    assert(setSR(&v, &o) == 0 && observed.mode == expected && observed.presets[1] == 2);
    settings::config.model = 11;
    beforeEvaluate();
    beforeEvaluate();
    assert(superResolutionActive() && appliedDlaa() == settings::config.dlaa && appliedModel() == 11);
    for (int i = 0; i < 5; ++i) beforePresent();
    assert(!superResolutionActive());
    assert(calls == 2 && observed.presets[2] == 11 && o.presets[2] == 3);
    settings::config.model = 13;
    beforeEvaluate();
#ifdef LATEST_DLSS
    assert(observed.presets[0] == 13);
#else
    assert(observed.presets[0] == 1);
#endif
    settings::config.model = 1;
    beforeEvaluate();
    unsigned recommendedCalls = calls;
    beforeEvaluate();
    assert(calls == recommendedCalls);
    reconfigureMode(expected, 1);
#ifdef LATEST_DLSS
    constexpr std::array<U, 6> recommended{11, 11, 11, 13, 12, 11};
    assert(appliedModel() == 1 && model(true) == 1 && hints(model(true)) == recommended);
    assert(std::equal(recommended.begin(), recommended.end(), observed.presets));
#else
    assert(!appliedModel() && !configuredModel() && !model(true));
    assert(std::equal(std::begin(o.presets), std::end(o.presets), observed.presets));
#endif
    reconfigure(settings::config.dlaa, 0);
    settings::config.model = 0;
    beforeEvaluate();
    assert(observed.presets[2] == 3);
    o.header.next = &o;
    assert(setSR(&v, &o) == 0 && observed.mode == 3);
    settings::config.model = 11;
    beforeEvaluate();
    assert(observed.presets[0] == 1);

    assert(resolve(1000, "slDLSSGSetOptions", &fn) == 0);
    auto setG = reinterpret_cast<SetFg>(fn);
    assert(resolve(1000, "slDLSSGGetState", &fn) == 0);
    auto getG = reinterpret_cast<GetFg>(fn);
    FgOptions g{{nullptr, 0xfac5f1cb, {}, 3}, 1, 1, {}};
    settings::config.mfg = 4;
    assert(setG(&v, &g) == 0 && generated.count == 1 && gameFrameGenerationEnabled());
    FgState state{};
    state.header.type = 0xcc8ac8e1;
    state.header.version = 3;
    assert(getG(&v, &state, nullptr) == 0 && maxFrameMultiplier() == 4);
    beforePresent();
    beforePresent();
    assert(fgCalls == 2 && generated.count == 3 && g.count == 1);
    settings::config.enabled = true;
    beforePresent();
    assert(generated.mode == 0 && stereoCompatible());
    settings::config.separation = 0;
    beforePresent();
    assert(generated.mode == 1 && generated.count == 3);
    // A direct NGX startup profile suppresses Streamline even if the
    // player changes to mono during play.
    settings::config.prepareMfg = true;
    beforePresent();
    assert(generated.mode == 0 && stereoCompatible());
    settings::config.prepareMfg = false;
    beforePresent();
    assert(generated.mode == 1 && generated.count == 3);
    // A successful fallback to the game's active FG request must not
    // authorize stereo, even when suppression was requested live.
    settings::config.separation = 0.02f;
    rejectOff = true;
    unsigned previous = fgCalls;
    beforePresent();
    beforePresent();
    assert(fgCalls == previous + 2 && generated.mode == 1 && generated.count == 1);
    assert(!stereoCompatible() && gameFrameGenerationEnabled());
    assert(setG(&v, &g) == 0 && !stereoCompatible());
    rejectOff = false;
    assert(setG(&v, &g) == 0 && stereoCompatible() && generated.mode == 0);
    g.header.next = &g;
    assert(setG(&v, &g) == 0 && !stereoCompatible() && generated.mode == 1);
    g.header.next = nullptr;
    assert(setG(&v, &g) == 0 && stereoCompatible());
    settings::config.enabled = false;
    settings::config.separation = 0.02f;
    settings::config.mfg = 6;
    beforePresent();
    assert(generated.count == 1);
    settings::config.mfg = 1;
    beforePresent();
    assert(generated.mode == 0);
    settings::config.mfg = 0;
    beforePresent();
    assert(generated.mode == 1 && generated.count == 1);
    g.mode = 0;
    assert(setG(&v, &g) == 0 && !gameFrameGenerationEnabled());
    settings::config.mfg = 3;
    beforePresent();
    assert(generated.mode == 0);

    reject = true;
    g.mode = 1;
    settings::config.mfg = 4;
    assert(setG(&v, &g) == 0 && generated.count == 1);
    o.header.next = nullptr;
    assert(setSR(&v, &o) == 0 && observed.mode == expected && observed.presets[0] == 1);
    assert(appliedModel() == 0);
    for (int frame = 0; frame < 61; ++frame) {
        beforeEvaluate();
        for (int i = 0; i < 4; ++i) beforePresent();
    }
    assert(presentationRatio() == 4.0f);
    auto unload = reinterpret_cast<Load>(wrap("slSetFeatureLoaded", reinterpret_cast<void*>(loadTest), false));
    auto end = reinterpret_cast<Shutdown>(wrap("slShutdown", reinterpret_cast<void*>(endTest), false));
    assert(!stereoCompatible());
    assert(unload(generation, false) == 0 && !gameFrameGenerationEnabled() && !maxFrameMultiplier());
    assert(stereoCompatible());
    assert(end() == 0 && !superResolutionActive());
    unsigned savedSR = calls, savedFG = fgCalls;
    settings::config.mfg = 1;
    settings::config.model = 0;
    beforeEvaluate();
    beforePresent();
    assert(calls == savedSR && fgCalls == savedFG);

    assert(configuredDlaa() == settings::config.dlaa && configuredModel() == 0);
    reconfigure(!settings::config.dlaa, 13);
    assert(configuredDlaa() != settings::config.dlaa && configuredModel() == 13);
    reconfigure(settings::config.dlaa, 99);
    assert(configuredDlaa() != settings::config.dlaa && configuredModel() == 13);
    legacy.mode = 3;
    assert(old(0, &legacy, 5, 0) && oldMode == legacyExpected(expected == 6 ? 3u : 6u));
    wrap("slFreeResources", reinterpret_cast<void*>(oldFree), true);
    assert(freeLegacyResources() && releases == 1);
    assert(freeLegacyResources() && releases == 1);

    // Both sizing and evaluation must agree without mutating the caller.
    auto oldSizing = reinterpret_cast<LegacySettings>(wrap("slGetFeatureSettings",
                                                reinterpret_cast<void*>(legacySize), true));
    assert(resolve(0, "slDLSSGetOptimalSettings", &fn) == 0);
    auto sizing = reinterpret_cast<GetOptimal>(fn);
    LegacyLimits limits{};
    LegacyOptimal oldAnswer{{}, 0, &limits};
    Optimal answer{};
    answer.header = {nullptr, 0xef1d0957, {}, 1};
    for (int selection : {1, 2, 3, 4, 6, 0}) {
        reconfigureMode(selection, 0);
        U wanted = selection ? U(selection) : 3;
        assert(configuredMode() == selection);
        assert(oldSizing(0, &legacy, &oldAnswer) && optimalMode == legacyExpected(wanted));
        assert(old(0, &legacy, 5, 0) && oldMode == legacyExpected(wanted) && legacy.mode == 3);
        assert(sizing(&o, &answer) == 0 && optimalMode == wanted);
        if (selection) assert(answer.min == answer.render && answer.max == answer.render);
        else assert(answer.min != answer.max);
        assert(setSR(&v, &o) == 0 && observed.mode == wanted && o.mode == 3);
        assert(appliedMode() == int(wanted));
    }
    // Dynamic 60 can select any size up to the display, even after a
    // successful named-mode change. Keep the chosen input fixed until
    // the user returns to Game. Do not alter invalid or extended answers.
    graphics::fixed = false;
    reconfigureMode(3, 0);
    assert(sizing(&o, &answer) == 0 && answer.render == answer.min && answer.render == answer.max);
    answer.header.next = &answer;
    assert(sizing(&o, &answer) == 0 && answer.min != answer.max);
    answer.header.next = nullptr;
    brokenLimits = true;
    assert(sizing(&o, &answer) == 0 && answer.min.width && !answer.max.width);
    brokenLimits = false;
    reconfigureMode(0, 0);
    assert(sizing(&o, &answer) == 0 && answer.min != answer.max);
    graphics::fixed = true;
    // Native selection in Game mode, extension chains and invalid limits
    // all retain the game's own minimum, even with a DLAA output.
    o.mode = 6;
    assert(sizing(&o, &answer) == 0 && answer.min != answer.max);
    reconfigureMode(6, 0);
    answer.header.next = &answer;
    assert(sizing(&o, &answer) == 0 && answer.min != answer.max);
    answer.header.next = nullptr;
    brokenLimits = true;
    assert(sizing(&o, &answer) == 0 && answer.min.width && !answer.max.width);
    brokenLimits = false;
    o.mode = 3;
    reconfigureMode(0, 0);
    for (int invalid : {-1, 5, 7}) {
        reconfigureMode(invalid, 11);
        assert(!configuredMode() && !configuredModel());
    }
    settings::config.dlaa = false;
    settings::config.mfg = 0;
    reject = false;
    beforeEvaluate();
    assert(!supportsCustomScale(32) && !supportsCustomScale(101));
    assert(!supportsCustomScale(34) && !supportsCustomScale(49));
    assert(supportsCustomScale(50));
    assert(supportsCustomScale(75));
    Size endpoint{};
    assert(fits({{853, 480}, {853, 480}, {853, 480}}, {2560, 1440}, 33, endpoint));
    assert((endpoint == Size{853, 480}));
    graphics::fixed = false;
    assert(!supportsCustomScale(75));
    graphics::fixed = true;
    graphics::nativeOff = false;
    assert(!supportsCustomScale(75));
    graphics::nativeOff = true;
    graphics::refresh = false;
    assert(!supportsCustomScale(75));
    graphics::refresh = true;
    settings::config.mfg = 2;
    reconfigureMode(75, 0);
    assert(configuredMode() == 0);
    settings::config.prepareMfg = true;
    reconfigureMode(75, 0);
    assert(configuredMode() == 75);
    assert(!matchesCustomExtent(75, 1440, 808));
    assert(sizing(&o, &answer) == 0 && setSR(&v, &o) == 0);
    assert(matchesCustomExtent(75, 1440, 808));
    assert(!matchesCustomExtent(75, 1440, 810));
    assert(!matchesCustomExtent(50, 1440, 808));
    reconfigureMode(0, 0);
    settings::config.prepareMfg = false;
    settings::config.mfg = 0;
    settings::config.dlaa = true;
    reconfigureMode(75, 0);
    assert(configuredMode() == 0);
    settings::config.dlaa = false;
    struct Check { int percent; U expected; Size render; };
    for (auto test : {Check{33, 4, {640, 360}}, Check{50, 1, {960, 544}}, Check{58, 2, {1112, 624}},
                      Check{75, 3, {1440, 808}}, Check{100, 6, {1920, 1080}}}) {
        reconfigureMode(0, 0);
        assert(oldSizing(0, &legacy, &oldAnswer));
        reconfigureMode(test.percent, 0);
        assert(configuredMode() == test.percent);
        // A legacy constants submission can precede sizing on another thread.
        assert(old(0, &legacy, 5, 0) && oldMode == legacyExpected(test.expected) && !appliedScale());
        assert(oldSizing(0, &legacy, &oldAnswer) && optimalMode == legacyExpected(test.expected));
        assert(oldAnswer.render == test.render);
        assert(limits.max == (test.percent == 33 ? test.render : legacy.output));
        assert(old(0, &legacy, 5, 0) && oldMode == legacyExpected(test.expected) && appliedScale() == test.percent);
        if (!legacyDlaa && test.percent == 100) assert(!appliedDlaa() && oldMode == 3);
        assert(sizing(&o, &answer) == 0 && optimalMode == test.expected && answer.render == test.render);
        assert(setSR(&v, &o) == 0 && observed.mode == test.expected && appliedScale() == test.percent);
    }
    reconfigureMode(0, 0);
    assert(oldSizing(0, &legacy, &oldAnswer));
    reconfigureMode(50, 0);
    assert(setG(&v, &g) == 0 && generated.mode == 0 && !supportsCustomScale(50));
    g.mode = 0;
    assert(setG(&v, &g) == 0 && generated.mode == 0 && supportsCustomScale(50));
    brokenLimits = true;
    assert(oldSizing(0, &legacy, &oldAnswer) && optimalMode == legacy.mode);
    assert(old(0, &legacy, 5, 0) && oldMode == legacy.mode && !appliedScale());
    assert(!configuredMode() && !supportsCustomScale(50));
    brokenLimits = false;
    assert(sizing(&o, &answer) == 0 && supportsCustomScale(50));
    reconfigureMode(50, 0);
    brokenLimits = true;
    assert(sizing(&o, &answer) == 0 && optimalMode == o.mode);
    assert(setSR(&v, &o) == 0 && observed.mode == o.mode && !appliedScale());
    assert(!configuredMode() && !supportsCustomScale(50));
    brokenLimits = false;
    assert(sizing(&o, &answer) == 0 && supportsCustomScale(50));
    // A native change to dynamic resolution withdraws the override.
    // Returning to fixed must be able to request a single fresh resize.
    reconfigureMode(50, 11);
    assert(sizing(&o, &answer) == 0 && optimalMode == 1);
    graphics::fixed = false;
    assert(sizing(&o, &answer) == 0 && optimalMode == o.mode);
    assert(!configuredMode() && configuredModel() == 11 && !supportsCustomScale(50));
    graphics::fixed = true;
    assert(supportsCustomScale(50));
    reconfigureMode(50, 11);
    assert(sizing(&o, &answer) == 0 && optimalMode == 1);
    assert(setSR(&v, &o) == 0 && appliedScale() == 50 && configuredMode() == 50);
    graphics::nativeOff = false;
    assert(sizing(&o, &answer) == 0 && optimalMode == o.mode);
    assert(setSR(&v, &o) == 0 && observed.mode == o.mode && !appliedScale());
    assert(!configuredMode());
    graphics::nativeOff = true;
    assert(supportsCustomScale(50));
    reconfigureMode(50, 0);
    answer.header.next = &answer;
    assert(sizing(&o, &answer) == 0 && optimalMode == o.mode && !configuredMode());
    assert(!supportsCustomScale(50));
    answer.header.next = nullptr;
    assert(oldSizing(0, &legacy, &oldAnswer) && supportsCustomScale(50));
    reconfigureMode(50, 0);
    limits.next = &limits;
    assert(oldSizing(0, &legacy, &oldAnswer) && optimalMode == legacy.mode && !configuredMode());
    assert(!supportsCustomScale(50));
    limits.next = nullptr;
    reconfigureMode(4, 0);
    legacy.mode = o.mode = 0;
    assert(oldSizing(0, &legacy, &oldAnswer) && optimalMode == 0);
    assert(sizing(&o, &answer) == 0 && optimalMode == 0);
    assert(setSR(&v, &o) == 0 && !observed.mode && !appliedMode());
}
