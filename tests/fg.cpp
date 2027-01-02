// Exercise the actual presentation gates and ring bookkeeping in Wine.
// No game, NVIDIA runtime, DLL loading or D3D12 device is required.
#include "../src/fg.cpp"
#include <cassert>
#include <map>

void modLog(const char*, ...) {}
namespace motion {
ID3D12Resource* Recorder::record(ID3D12Device*, ID3D12GraphicsCommandList*, Slot&,
                                const View&, const View&, UINT, UINT, const History*) { return nullptr; }
}
namespace settings {
Settings config;
Settings get() { return config; }
}
namespace graphics {
bool disabled = true;
bool nativeFgDisabled() { return disabled; }
}
namespace dlss {
bool inGame;
int scale;
int appliedScale() { return scale; }
bool matchesCustomExtent(int percent, unsigned, unsigned) { return scale == percent; }
bool gameFrameGenerationEnabled() { return inGame; }
bool stereoCompatible() { return !inGame; }
}
namespace stereo {
bool neuralScene(const eyes::Frame&, ID3D12Resource**) { return false; }
bool blendNeural(ID3D12GraphicsCommandList*, ID3D12Resource*, ID3D12Resource*, ID3D12Resource*,
                 unsigned, float, int, const eyes::Frame&) { return false; }
bool pairColors(const eyes::Frame&, ID3D12Resource**, ID3D12Resource**) { return false; }
bool packGenerated(ID3D12GraphicsCommandList*, ID3D12Resource*, ID3D12Resource*, ID3D12Resource*,
                   bool, unsigned, unsigned) { return false; }
}

namespace fg {
// Exercise the same NGX setters used on a real frame. Guide coordinates
// are in input pixels, including at custom resolutions and with DLAA off.
struct NeuralParameters {
    void** vtable;
    std::map<std::string, float> values;
    std::map<std::string, ID3D12Resource*> resources;

    static void image(void* object, const char* key, ID3D12Resource* value) {
        static_cast<NeuralParameters*>(object)->resources[key] = value;
    }
    template<class T>
    static void put(void* object, const char* key, T value) {
        static_cast<NeuralParameters*>(object)->values[key] = float(value);
    }
    static void pointer(void*, const char*, void*) {}
    NeuralParameters() {
        static void* table[]{reinterpret_cast<void*>(pointer), reinterpret_cast<void*>(image), nullptr,
            reinterpret_cast<void*>(put<int>), reinterpret_cast<void*>(put<UINT>),
            nullptr, reinterpret_cast<void*>(put<float>), reinterpret_cast<void*>(put<UINT64>)};
        vtable = table;
    }
};

void checkMotionBinding() {
    Generator g;
    NeuralParameters params;
    g.params = {&params};
    g.previous.width = 3840;
    g.previous.height = 2160;
    auto& f = g.frames[1];
    auto* raw = reinterpret_cast<ID3D12Resource*>(1);
    auto* result = reinterpret_cast<ID3D12Resource*>(2);
    auto* foreign = reinterpret_cast<ID3D12Resource*>(3);
    f.motion.Attach(raw);
    f.repair.output.Attach(result);
    const eyes::Frame right{42, 21, 1, true};
    const auto expect = [&](eyes::Frame eye, ID3D12Resource* input, ID3D12Resource* expected) {
        f.eye = eye;
        g.inputs(f, 3, nullptr, input);
        assert(params.resources.at("DLSSG.MVecs") == expected);
        neural::parameters(g.params, 3840, 2160, 2560, 1440, nullptr, nullptr, nullptr,
                           f.motionInput(input), f.camera.scale, f.camera.jitter, true, false, {});
        assert(params.resources.at("DLSSNR.MVec") == expected);
    };
    expect(right, result, result);
    expect(right, nullptr, raw); // output from a prior submission remains allocated
    expect(right, foreign, raw);
    expect({}, result, raw);
    expect({41, 21, 0, true}, result, raw);
    expect({42, 0, 1, true}, result, raw);
    for (auto flag : {&eyes::Frame::reset, &eyes::Frame::suppress, &eyes::Frame::retired}) {
        auto stale = right;
        stale.*flag = true;
        expect(stale, result, raw);
    }
    f.motion.Detach();
    f.repair.output.Detach();
}

void checkNeuralInputs() {
    NeuralParameters state;
    ngx::Params params{&state};
    settings::Settings s;
    const float scale[]{1.f, -1.f}, jitter[]{.25f, -.5f};
    const auto output = reinterpret_cast<ID3D12Resource*>(1);
    const auto input = reinterpret_cast<ID3D12Resource*>(2);
    const auto depth = reinterpret_cast<ID3D12Resource*>(3);
    const auto motion = reinterpret_cast<ID3D12Resource*>(4);
    neural::configure(params, 3840, 2160, 2);
    assert(state.values.at("DLSSNR.Hint.Render.Preset") == 2);
    for (int i = 0; i < 3; ++i) {
        s.neuralLook = i;
        const auto look = neural::look(s);
        neural::parameters(params, 3840, 2160, 2880, 1624, input, output, depth, motion,
                           scale, jitter, true, i == 0, look);
        auto& p = state.values;
        assert(p.at("DLSSNR.ColorSubrectWidth") == 3840);
        assert(p.at("DLSSNR.OutputSubrectHeight") == 2160);
        assert(p.at("DLSSNR.DepthSubrectHeight") == 1624);
        assert(p.at("DLSSNR.MVecSubrectWidth") == 2880);
        assert(p.at("DLSSNR.MVecScaleX") == 2880 && p.at("DLSSNR.MVecScaleY") == -1624);
        assert(p.at("Jitter.Offset.X") == .25f && p.at("Jitter.Offset.Y") == -.5f);
        assert(p.at("DLSSNR.DepthInverted") == 1 && p.at("DLSSNR.Reset") == (i == 0));
        assert(p.at("DLSSNR.Style") == 1 && p.at("DLSSNR.UseAutoMask") == 1);
        assert(p.at("DLSSNR.LocalToneStrength") == look.tone);
        assert(p.at("DLSSNR.LocalStructureStrength") == look.structure);
        assert(p.at("DLSSNR.SkinStructureStrength") == look.skin);
        assert(state.resources.at("DLSSNR.Color") == input);
        assert(state.resources.at("DLSSNR.Output") == output);
        assert(state.resources.at("DLSSNR.Depth") == depth);
        assert(state.resources.at("DLSSNR.MVec") == motion);
        assert(!state.resources.at("DLSSNR.ControlMask"));
    }
}

// Only the completion value is meaningful. The ring must never treat a
// device removal sentinel as proof that all submissions have retired.
struct FakeFence final : ID3D12Fence {
    UINT64 done{};
    UINT64 STDMETHODCALLTYPE GetCompletedValue() override { return done; }
    ULONG STDMETHODCALLTYPE AddRef() override { return 2; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID, void**) override { return E_NOINTERFACE; }
    HRESULT STDMETHODCALLTYPE GetPrivateData(REFGUID, UINT*, void*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE SetPrivateData(REFGUID, UINT, const void*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE SetPrivateDataInterface(REFGUID, const IUnknown*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE SetName(LPCWSTR) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE GetDevice(REFIID, void**) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE SetEventOnCompletion(UINT64, HANDLE) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE Signal(UINT64) override { return E_NOTIMPL; }
};

void checkRetirement() {
    FakeFence fence;
    Generator ring;
    ring.fence = &fence;
    for (auto& f : ring.frames) f.serial = 12;
    ring.outputsInUse = true;
    fence.done = 11;
    assert(!ring.reserve() && !failed);
    ring.trimIdle();
    assert(ring.outputsInUse);
    fence.done = 12;
    ring.frames[0].id = 1;
    ring.trimIdle();
    assert(ring.outputsInUse && ring.reserve() == &ring.frames[1]);
    ring.frames[0].id = 0;
    ring.trimIdle();
    assert(!ring.outputsInUse && ring.reserve() == &ring.frames[0]);
    fence.done = UINT64_MAX;
    assert(!ring.reserve() && failed);
    failed = false;
}

void check(const std::string_view scenario) {
    const bool laboratory = scenario == "lab" || scenario == "probe";
    for (auto name : {L"QUIVER_LAB", L"QUIVER_LAB_RUN_DIR", L"FIREFLY_FG_PROXY",
                      L"FIREFLY_FG_VSYNC", L"FIREFLY_DLSSNR", L"JACKSON_DLSSNR"})
        SetEnvironmentVariableW(name, nullptr);
    if (laboratory) {
        SetEnvironmentVariableW(L"QUIVER_LAB", L"1");
        SetEnvironmentVariableW(L"QUIVER_LAB_RUN_DIR", L"test");
        SetEnvironmentVariableW(L"FIREFLY_FG_VSYNC", L"1");
    }
    if (scenario == "probe") {
        SetEnvironmentVariableW(L"FIREFLY_DLSSNR", L"2");
        SetEnvironmentVariableW(L"JACKSON_DLSSNR", L"2");
    }
    auto& s = settings::config;
    s.prepareMfg = scenario == "proxy" || scenario == "lab";
    s.mfg = 2;
#ifdef LATEST_DLSS
    constexpr bool latest = true;
#else
    constexpr bool latest = false;
#endif
    const bool expectProxy = latest && s.prepareMfg;
    assert(requested() == expectProxy);
    assert(!prepared() && !enabled() && !neuralActive());
    // The real option is latched before the initial swapchain is created.
    s.prepareMfg = !s.prepareMfg;
    assert(requested() == expectProxy);

    auto step = [](UINT interval = 0, UINT flags = 0, bool virtualized = true) {
        // Empty capture queue, so the callback never dereferences a GPU object.
        assert(present(nullptr, nullptr, interval, flags, nullptr, virtualized) == 0);
    };
    if (expectProxy) {
        checkRetirement();
        limit = 4;
        step(0, DXGI_PRESENT_ALLOW_TEARING);
        assert(prepared() && enabled() && sdrOutput() && maxMultiplier() == 4);
        s.scale = 75;
        assert(!enabled());
        dlss::scale = 75;
        assert(enabled());
        s.scale = 0;
        assert(!enabled());
        dlss::scale = 0;
        assert(enabled());
        s.mfg = 6;
        assert(!enabled());
        limit = 6;
        assert(enabled() && maxMultiplier() == 6);
        s.mfg = 4;
        s.enabled = true;
        s.dlaa = true;
        assert(enabled());
        eyes::Frame l{123, 62, 0, true};
        eyes::Frame r{124, 62, 1, true};
        assert(classify(l, l, true) == GuideUse::retain);
        assert(classify(r, l, true) == GuideUse::retain);
        assert(classify(l, r, true) == GuideUse::left);
        assert(classify(r, r, true) == GuideUse::right);
        assert(classify(l, r, false) == GuideUse::discard);
        assert(classify({}, r, true) == GuideUse::discard);
        auto retired = r;
        retired.retired = true;
        assert(classify(r, retired, true) == GuideUse::discard);
        assert(classify(l, retired, true) == GuideUse::discard);
        assert(classify({125}, retired, true) == GuideUse::retain);
        const eyes::Frame mono{124};
        assert(classifyMono({123}, mono) == MonoUse::discard);
        assert(classifyMono({124}, mono) == MonoUse::exact);
        assert(classifyMono({125}, mono) == MonoUse::retain);
        assert(classifyMono({}, mono) == MonoUse::fallback);
        assert(classifyMono({124}, {}) == MonoUse::fallback);
        assert(classifyMono(r, mono) == MonoUse::discard);
        assert(classifyMono(r, {123}) == MonoUse::retain);
        assert(&guideSet(l) != &guideSet(r));
        guideSet(l).depth.width = 1920;
        guideSet(r).depth.width = 3840;
        assert(guideSet(l).depth.width == 1920 && guideSet(r).depth.width == 3840);
        l.swap = true;
        assert(classify(l, r, true) == GuideUse::discard);
        l.swap = false;
        --l.number;
        assert(classify(l, r, true) == GuideUse::discard);
        ++l.number;
        --l.pair;
        assert(classify(l, r, true) == GuideUse::discard);
        s.independent = false;
        assert(!enabled());
        s.independent = true;
#ifdef LOCAL_DLSSNR
        neuralSupported = true;
        s.neural = true;
        assert(enabled() && neuralEnabled(s));
        s.neuralOriginal = true;
        assert(enabled() && !neuralEnabled(s)); // prepared MFG continues
        s.neuralOriginal = false;
        s.mfg = 1;
        assert(enabled() && neuralEnabled(s));
        s.neural = false;
        assert(!enabled());
        s.mfg = 4;
#endif
        dlss::inGame = true;
        assert(!enabled());
        dlss::inGame = false;
        s.enabled = false;
        graphics::disabled = false;
        assert(!enabled());
        graphics::disabled = true;
        colorSpace(DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020);
        assert(!prepared() && !enabled());
        assert(!sdrOutput() && std::string_view(presentationIssue()) == "Turn off HDR");
        colorSpace(DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709);
        step(0, 0, false);
        assert(!prepared() && !enabled());
        step(1, 0);
        assert(prepared() == laboratory);
        assert(laboratory ? !presentationIssue() : std::string_view(presentationIssue()) == "Turn off VSync");
        step(1, DXGI_PRESENT_ALLOW_TEARING);
        assert(!prepared());
        step(2, 0);
        assert(!prepared());
        step(0, DXGI_PRESENT_DO_NOT_WAIT);
        assert(!prepared());
        step();
        auto& g = generator();
        g.window = 0;
        for (int i = 0; i < 30; ++i) {
            g.extraCount += 3;
            step();
        }
        assert(presentationRatio() == 4.f);
        // Allow three pairs of command lists to be recorded before Execute.
        for (UINT i = 1; i <= std::size(g.frames); ++i) {
            auto* slot = g.reserve();
            assert(slot);
            slot->id = i;
        }
        assert(!g.reserve());
        for (auto& f : g.frames) f.id = 0;
        g.handle = &g; // only checked for presence in stable()
        g.previous = {3840, 2160, 2560, 1440, DXGI_FORMAT_R10G10B10A2_UNORM};
        auto paired = g.previous;
        paired.paired = true;
        g.reset = false;
        assert(g.stable(paired) && g.reset);
        g.previous = paired;
        auto single = paired;
        single.paired = false;
        g.reset = false;
        assert(g.stable(single) && g.reset);
        // Existing views survive a round trip without GPU work. A fake
        // handle is sufficient as create must return before touching NGX.
        g.fgFormat = g.nrFormat = paired;
        g.nrHandles[0] = &g;
        g.nrHandles[1] = g.companion = &g.frames[1];
        for (const auto& fmt : {single, paired}) {
            assert(g.create(g.frames[0], nullptr, fmt, false));
            assert(g.create(g.frames[0], nullptr, fmt, true));
            assert(g.handle == &g && g.nrHandles[0] == &g);
            assert(g.companion == &g.frames[1] && g.nrHandles[1] == &g.frames[1]);
        }
        g.companion = g.nrHandles[0] = g.nrHandles[1] = nullptr;
        g.previous = single;
        auto changed = g.previous;
        for (int i = 0; i < 60; ++i) {
            changed.rw = 2400 + (i % 2) * 16;
            assert(!g.stable(changed));
        }
        for (int i = 0; i < 28; ++i) assert(!g.stable(changed));
        assert(g.stable(changed) && g.stable(g.previous));
        g.signalFailed = true;
        g.clear();
        assert(g.handle == &g); // cannot prove GPU retirement, so retain
        g.signalFailed = false;
        g.handle = nullptr;
        resize();
        assert(!prepared() && presentationRatio() == 0);
    } else if (latest && neuralAllowed() && (scenario == "probe" || scenario == "owner")) {
        checkNeuralInputs();
        assert(tracking() && !neuralAvailable());
        s.mfg = 0;
        neuralSupported = true;
        step();
        if (scenario == "owner") {
            assert(neuralAvailable() && !enabled());
            s.neural = true;
        }
        assert(neuralAvailable() && enabled());
        s.mfg = 1;
        assert(enabled());
        s.mfg = 2;
        assert(!enabled());
        s.mfg = 0;
        dlss::inGame = true;
        assert(!enabled());
        dlss::inGame = false;
        s.enabled = true;
        assert(enabled() && neuralEnabled(s));
        s.independent = false;
        assert(!enabled());
        s.independent = true;
        s.neuralOriginal = true;
        assert(!enabled() && neural::look(s).blend == 0);
        s.neuralOriginal = false;
        s.neuralBlend = 0;
        assert(!enabled());
        s.neuralBlend = 1;
        auto subtle = neural::look(s);
        assert(subtle.tone == 0 && subtle.skin == 0 && subtle.style == 1);
        s.neuralLook = 1;
        auto balanced = neural::look(s);
        s.neuralLook = 2;
        auto full = neural::look(s);
        assert(subtle.blend < balanced.blend && balanced.blend < full.blend && full.blend == 1);
        assert(subtle.structure < balanced.structure && balanced.structure < full.structure);
        s.neuralSkin = .1f;
        s.neuralTone = .2f;
        s.neuralStructure = 3.f;
        s.neuralStyle = 2;
        auto custom = neural::look(s);
        assert(custom.skin == .1f && custom.tone == .2f && custom.structure == 2 && custom.style == 2);
        s.enabled = false;
        unsigned char constants[420]{};
        constants[416] = constants[418] = 1;
        camera(constants, 0, true);
        Camera latestView{};
        assert(views.take(0, {}, latestView));
        assert(latestView.ortho && !latestView.paused && latestView.jittered);
        step(1, 0);
        assert(enabled() && neuralAvailable());
        step(2, 0);
        assert(!enabled() && !neuralAvailable());
    } else {
        assert(!enabled() && !requested());
#ifndef LOCAL_DLSSNR
        assert(!tracking());
#endif
    }
}
}

int main(int argc, char** argv) {
    assert(argc == 2);
    fg::checkMotionBinding();
    fg::check(argv[1]);
}
