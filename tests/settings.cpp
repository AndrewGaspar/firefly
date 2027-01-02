// Exercise the Windows SDK against a local, in-process Quiver protocol peer.
#include "settings.h"
#include "audio.h"
#include "comfort.h"
#include "display.h"
#include "dlss.h"
#include "graphics.h"
#include "head.h"
#include "fg.h"
#include "presentation_rates.h"

#include <windows.h>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>
#include <string_view>

namespace display {
int monitor = -1;
int stereo() { return monitor; }
}

namespace head {
Status current = Status::off;
unsigned requests{}, clears{};
bool done{};
Status status() { return current; }
void recenter() { ++requests; current = Status::measuring; }
void clear() { ++clears; current = Status::centred; done = true; }
bool takeCentre(float (&xyz)[3]) {
    if (!done) return false;
    done = false;
    xyz[0] = current == Status::tracked ? -0.0236f : 0;
    xyz[1] = current == Status::tracked ? 0.0172f : 0;
    xyz[2] = current == Status::tracked ? 0.6102f : 0;
    return true;
}
}

namespace dlss {
bool fgEnabled;
unsigned limit;
unsigned maxFrameMultiplier() { return limit; }
bool gameFrameGenerationEnabled() { return fgEnabled; }
bool incompatible;
bool stereoCompatible() { return !incompatible; }
bool supportsCustomScale(int percent) { return percent != 98; }
int scale;
int appliedScale() { return scale; }
bool sr, split;
bool superResolutionActive() { return sr; }
bool independentHistory() { return split; }
bool appliedDlaa() { return false; }
int appliedMode() { return 0; }
int appliedModel() { return 0; }
float presentationRatio() { return 0; }
}
namespace stereo { bool hasDepth() { return false; } }
namespace fg {
PresentationCounts counts;
PresentationCounts presentationCounts() { return counts; }
bool ready;
bool neural;
bool neuralAllowed() {
#ifdef LOCAL_DLSSNR
    return true;
#else
    return false;
#endif
}
bool neuralAvailable() { return neural; }
bool neuralActive() { return neural; }
bool requested() { return ready; }
bool prepared() { return ready; }
const char* blocker;
const char* presentationIssue() { return blocker; }
unsigned maxMultiplier() { return 6; }
float presentationRatio() { return 2.0f; }
}
namespace audio {
bool supported;
bool available() { return supported; }
float master, sfx, music, dialog, movie;
void setGains(float a, float b, float c, float d, float e) {
    master = a; sfx = b; music = c; dialog = d; movie = e;
}
void report() {}
}
namespace comfort {
bool supported;
bool available() { return supported; }
bool fovAvailable() { return supported; }
}

namespace graphics {
bool supported;
bool available() { return supported; }
bool canRefresh;
bool canRefreshDlss() { return canRefresh; }
bool nativeFgDisabled() { return !dlss::fgEnabled; }
bool fixed;
bool fixedDlss() { return fixed; }
bool fsrFrameGeneration() { return false; }
}

#include "sdk_peer.h"

namespace {

void checkPresentationRates() {
    using namespace std::chrono_literals;
    fg::PresentationRates rates;
    const fg::PresentationRates::Clock::time_point start{};
    // 40 complete pairs a second, 4x, plus 20 physical repeats a second.
    assert(!rates.update({100, 300, 450, 1, true, true}, start));
    assert(!rates.update({101, 303, 455, 1, true, true}, start + 25ms));
    auto sample = rates.update({120, 360, 540, 1, true, true}, start + 500ms);
    assert(sample && sample->base == 40 && sample->generated == 120 && sample->ratio == 4);
    // No generated frames despite repeated physical output and an active proxy.
    sample = rates.update({140, 360, 580, 1, true, true}, start + 1000ms);
    assert(sample && sample->base == 40 && sample->generated == 0 && sample->ratio == 1);
    // Count the actual partially delivered burst, without rounding up.
    sample = rates.update({160, 390, 630, 1, true, true}, start + 1500ms);
    assert(sample && sample->ratio == 2.5);
    // Stalls, resize, mode changes, native generation and counter reset.
    sample = rates.update({161, 393, 634, 1, true, true}, start + 3500ms);
    assert(sample && !sample->base && !sample->generated);
    assert(!rates.update({161, 393, 675, 1, true, true}, start + 4000ms));
    assert(!rates.update({0, 0, 0, 2, false, true}, start + 4100ms));
    sample = rates.update({30, 30, 60, 2, false, true}, start + 4600ms);
    assert(sample && sample->base == 60 && sample->ratio == 2);
    sample = rates.update({35, 35, 70, 2, false, false, true}, start + 4700ms);
    assert(sample && !sample->base && !sample->generated);
    assert(!rates.update({65, 35, 130, 2, false, false, true}, start + 5200ms));
    assert(!rates.update({95, 35, 190, 2, false, false}, start + 5700ms));
    sample = rates.update({125, 35, 220, 2, false, false}, start + 6200ms);
    assert(sample && sample->base == 60 && sample->ratio == 1);
    assert(!rates.update({4, 0, 4, 2, false, false}, start + 6700ms));
}

void testRenderOptions(bool first) {
    for (const auto& opt : graphics::renderOptions) {
        std::array<unsigned char, 0x500> frame;
        frame.fill(0xaa);
        auto field = frame.data() + (first ? opt.part1 : opt.part2);
        auto width = opt.flag ? 1u : 4u;
        const auto invalid = frame;
        assert(opt.apply(frame.data(), first, 0) == -1 && frame == invalid);
        std::memset(field, 0, width);
        const auto original = frame;
        assert(opt.apply(frame.data(), first, -1) == 0 && frame == original);
        assert(opt.apply(frame.data(), first, opt.maximum + 1) == 0 && frame == original);
        assert(opt.apply(frame.data(), first, opt.maximum) == 0);
        assert(opt.apply(frame.data(), first, 0) == opt.maximum && frame == original);
    }
}

void rewrite(const char* text) {
    FILE* f = std::fopen(MOD_ID ".ini", "wb");
    assert(f && std::fputs(text, f) >= 0 && !std::fclose(f));
    Sleep(300);
    settings::poll();
}

void checkWindowView() {
    // One command can change method, restore separation and request
    // calibration in any order. Do not store or replay the action itself.
    send(R"({"t":"set","seq":120,"values":{"head.recentre":{"text":"here"},"head.mode":{"text":"miniature"},"head.aim":{"text":"move"},"head.motion":{"text":"0.45"},"head.reach":{"text":"70"},"head.distance":{"text":"830"},"head.screen_width":{"text":"735"},"head.centre":{"text":"-13, 23, 550"},"stereo.separation":{"text":"0.006"}}})");
    expect({"\"seq\":120", "\"head.recentre\":\"keep\"", "\"persist\":true"});
    auto c = settings::get();
    assert(head::requests == 1 && c.headTracking && !c.holdAim && c.headMotion == .45f);
    assert(c.headReach == .07f && c.panelWidth == .735f && c.seatDistance == .83f);
    assert(c.headCentre[0] == -.013f && c.headCentre[1] == .023f && c.headCentre[2] == .55f);
    send(R"({"t":"metrics_ok","ids":{")" MOD_ID R"(.head.eyes":7}})");
    eyes::Frame eye{};
    eye.stereo = true;
    eye.eye = 1;
    eye.pair = 25;
    auto display = [&](const char* status) {
        Sleep(120);
        settings::reportPair(eye, true);
        expect({status});
    };
    display("Measuring centre");
    head::current = head::Status::tracked;
    head::done = true;
    expect({"\"head.centre\":\"-24,17,610\"", "\"persist\":true"});
    c = settings::get();
    assert(c.headCentre[0] == -.024f && c.headCentre[1] == .017f && c.headCentre[2] == .610f);
    display("Tracking eyes");
    head::current = head::Status::held;
    display("Tracking lost");
    head::current = head::Status::timedOut;
    display("F8 to retry");
    head::current = head::Status::missing;
    display("Check hypxr-eyes");
    send(R"({"t":"set","seq":121,"values":{"head.recentre":{"text":"middle"}}})");
    expect({"\"seq\":121", "\"head.recentre\":\"keep\"", "\"head.centre\":\"0,0,0\""});
    assert(head::clears == 1);
    for (float value : settings::get().headCentre) assert(value == 0);
    send(R"({"t":"set","seq":122,"values":{"head.mode":{"text":"life-size"},"head.aim":{"text":"free"},"head.motion":{"text":"nan"},"head.reach":{"text":"301"},"head.distance":{"text":"199"},"head.screen_width":{"text":"3001"},"head.centre":{"text":"0,0,0,0"},"head.recentre":{"text":"invalid"}}})");
    expect({"\"rejected\"", "head.recentre", "head.centre", "head.mode", "head.motion", "head.aim",
            "head.reach", "head.screen_width", "head.distance"});
    assert(settings::get().headTracking && head::requests == 1 && head::clears == 1);
    // Older INIs have no head section. A partial edit must leave unrelated
    // live settings alone, and an invalid vector cancels the whole INI edit.
    rewrite("[head]\nreach=270\ncentre=-1000,1000,200\nrecentre=here\n");
    expect({"\"head.recentre\":\"keep\""});
    c = settings::get();
    assert(c.headTracking && c.headMotion == .45f && c.headReach == .27f && c.headCentre[0] == -1);
    assert(head::requests == 2);
    rewrite("[head]\nreach=200\ncentre=0,0,199\nrecentre=middle\n");
    assert(settings::get().headReach == .27f && head::clears == 1);
    rewrite("[head]\nmode=miniature\nreach=200\nrecentre=here\n");
    assert(head::requests == 2 && settings::get().headReach == .2f);
    rewrite("[head]\nmode=off\n");
    assert(!settings::get().headTracking);
    display("Off");
}

void checkPrepared() {
    openPeer(settings::poll);
    settings::init();
    auto s = settings::get();
    assert(s.prepareMfg && s.neural == fg::neuralAllowed() && s.mfg == 2 && s.mfgHz == 165 && s.enabled && s.independent);
    assert(s.requestedMode() == 6 && !s.generationBlocksRefresh());
    assert(ConnectNamedPipe(pipeHandle, nullptr) || GetLastError() == ERROR_PIPE_CONNECTED);
    assert(receive().find("\"mod\":\"" MOD_ID "\"") != std::string::npos);
    send(R"({"t":"welcome","proto":3,"caps":["options","metrics"],"values":{}})");
    assert(receive().find("dlss.mfg_hz") != std::string::npos);
    assert(receive().find(MOD_ID ".generation") != std::string::npos);
    fg::ready = dlss::sr = dlss::split = graphics::canRefresh = graphics::fixed = true;
    dlss::fgEnabled = true;
    send(R"({"t":"set","seq":78,"values":{"dlss.scale":{"text":"75"}}})");
    assert(receive().find("Turn off frame generation") != std::string::npos);
    dlss::fgEnabled = false;
    send(R"({"t":"set","seq":70,"values":{"dlss.scale":{"text":"75"}}})");
    assert(receive().find("rejected") == std::string::npos);
    assert(settings::get().requestedMode() == 75 && !settings::get().generationBlocksRefresh());
    dlss::scale = 75;
    send(R"({"t":"set","seq":77,"values":{"dlss.mfg":{"text":"3"}}})");
    assert(receive().find("rejected") == std::string::npos && settings::get().mfg == 3);
    dlss::scale = 0;
    send(R"({"t":"set","seq":71,"values":{"dlss.scale":{"text":"3"},"dlss.mfg_hz":{"text":"144"}}})");
    assert(receive().find("rejected") == std::string::npos);
    assert(settings::get().requestedMode() == 3 && settings::get().mfgHz == 144);
    send(R"({"t":"set","seq":72,"values":{"dlss.dlaa":{"text":"1"},"dlss.model":{"text":"11"}}})");
    assert(receive().find("rejected") == std::string::npos);
    assert(settings::get().requestedMode() == 6 && settings::get().model == 11);
    dlss::fgEnabled = true;
    send(R"({"t":"set","seq":73,"values":{"dlss.mfg":{"text":"3"}}})");
    assert(receive().find("Disable in-game") != std::string::npos);
    dlss::fgEnabled = false;
    send(R"({"t":"set","seq":74,"values":{"dlss.mfg":{"text":"3"},"stereo.method":{"text":"depth"}}})");
    assert(receive().find("Independent cameras") != std::string::npos && settings::get().mfg == 3);
    send(R"({"t":"set","seq":75,"values":{"dlss.mfg":{"text":"6"},"stereo.method":{"text":"cameras"}}})");
    assert(receive().find("rejected") == std::string::npos && settings::get().mfg == 6);
    // Preparation is latched at startup. Changing the INI can adjust the
    // multiplier immediately, but cannot uninstall the virtual buffers.
    rewrite("[stereo]\nenabled=1\n[dlss]\nprepare_mfg=0\nmfg=3\n");
    assert(settings::get().prepareMfg && settings::get().mfg == 3);
    assert(!settings::get().neural);
#ifdef LOCAL_DLSSNR
    fg::neural = true;
    send(R"({"t":"set","seq":76,"values":{"dlss.mfg":{"text":"2"},"dlss.neural":{"text":"1"}}})");
    assert(receive().find("rejected") == std::string::npos);
    assert(settings::get().neural && settings::get().mfg == 2);
    send(R"({"t":"metrics_ok","ids":{")" MOD_ID R"(.generation":1,")" MOD_ID R"(.presented":2,")" MOD_ID R"(.neural":3}})");
#else
    send(R"({"t":"set","seq":76,"values":{"dlss.mfg":{"text":"2"}}})");
    assert(receive().find("rejected") == std::string::npos);
    send(R"({"t":"metrics_ok","ids":{")" MOD_ID R"(.generation":1,")" MOD_ID R"(.presented":2}})");
#endif
    dlss::scale = 75;
    settings::reportPair({}, true, "Waiting for matching eyes");
    expect({"Waiting for DLSS resolution change"});
    dlss::scale = 0;
    Sleep(110);
    settings::reportPair({}, true, "Waiting for matching eyes");
    expect({"Waiting for a complete camera pair"});
    Sleep(110);
    settings::reportSyncOverride(true);
    settings::reportPair({2, 1, 1, true}, true);
    expect({"2x requested, stereo pairs", "VSync off", "\"2\":2"});
#ifdef LOCAL_DLSSNR
    send(R"({"t":"set","seq":79,"values":{"dlss.neural_look":{"text":"1"},"dlss.neural_style":{"text":"2"},"dlss.neural_blend":{"text":"0.45"}}})");
    expect({"\"seq\":79"});
    Sleep(110);
    settings::reportPair({4, 2, 1, true}, true);
    expect({"Active, Balanced C, blend 45%"});
    send(R"({"t":"set","seq":80,"values":{"dlss.neural_original":{"text":"1"}}})");
    expect({"\"seq\":80"});
    Sleep(110);
    settings::reportPair({6, 3, 1, true}, true);
    expect({"Original, Balanced C, blend 45%"});
    assert(settings::get().neuralStrength() == 0 && settings::get().neuralBlend == 0.45f);
#endif
    settings::reportSyncOverride(false);
    Sleep(110);
    fg::blocker = "Turn off VSync";
    settings::reportPair({4, 2, 1, true}, true);
    expect({"Turn off VSync", "\"2\":0"});
    fg::blocker = nullptr;
    send(R"({"t":"metrics_ok","ids":{")" MOD_ID R"(.base_fps":4,")" MOD_ID R"(.generated_fps":5,")" MOD_ID R"(.fg_ratio":6,")" MOD_ID R"(.fg_active":7,")" MOD_ID R"(.base_views":8}})");
    // The requested multiplier remains 2x. Only successful presentations
    // drive the performance overlay, even when their count differs.
    fg::counts = {0, 0, 0, 1, true, true};
    settings::reportPair({8, 4, 1, true}, true);
    Sleep(350);
    fg::counts = {12, 36, 48, 1, true, true};
    settings::reportPair({32, 16, 1, true}, true);
    expect({"\"4\":", "\"5\":", "\"6\":4", "\"7\":\"on\"", "\"8\":2"});
    Sleep(350);
    fg::counts = {24, 36, 72, 1, true, true};
    settings::reportPair({56, 28, 1, true}, true);
    expect({"\"4\":", "\"5\":0", "\"6\":1", "\"7\":\"off\"", "\"8\":2"});
    settings::report(false);
    expect({"\"8\":1"});
    std::puts(MOD_ID " prepared stereo generation settings passed");
}
}

int main(int argc, char**) {
    SetEnvironmentVariableA("QUIVER_DISPLAY_STEREO", nullptr);
    SetEnvironmentVariableA("QUIVER_DISPLAY_MODE", nullptr);
    checkPresentationRates();
    if (argc > 1) {
        checkPrepared();
        return 0;
    }
#ifdef LOCAL_DLSSNR
    const bool neural = true;
#else
    const bool neural = false;
#endif
#ifdef LATEST_DLSS
    const bool latest = true;
#else
    const bool latest = false;
#endif
    const bool jackson = std::string(MOD_ID) == "jackson";
    if (neural) {
        assert(SetEnvironmentVariableA("QUIVER_LAB", "1"));
        assert(SetEnvironmentVariableA("QUIVER_LAB_RUN_DIR", "."));
    }
    testRenderOptions(!jackson);
    openPeer(settings::poll);
    settings::init();
    settings::init();
    auto initial = settings::get();
    using settings::StereoMode;
    assert(initial.stereoMode == StereoMode::Auto);
    assert(!initial.enabled && initial.independent && !initial.swapEyes && !initial.dlaa && !initial.mfg && !initial.model);
    assert(initial.separation == 0.006f && initial.convergence == 3.f);
    assert(initial.maxCrossed == 0.02f);
    assert(!initial.headTracking && initial.holdAim && initial.headMotion == 1);
    assert(initial.headReach == .2f && initial.panelWidth == .597f && initial.seatDistance == .6f);
    for (float x : initial.headCentre) assert(x == 0);
    assert(!initial.neural && !initial.neuralOriginal && initial.neuralLook == 0 && initial.neuralStyle == 1);
    assert(initial.neuralBlend == 1.f && initial.neuralSkin == -1.f && initial.neuralTone == -1.f &&
           initial.neuralStructure == -1.f);
    assert(ConnectNamedPipe(pipeHandle, nullptr) || GetLastError() == ERROR_PIPE_CONNECTED);
    assert(receive().find("\"mod\":\"" MOD_ID "\"") != std::string::npos);
    send(R"({"t":"welcome","proto":3,"caps":["options","metrics"],"values":{}})");
    auto ids = receive();
    assert(ids.find("stereo.enabled") != std::string::npos);
    assert(ids.find("stereo.method") != std::string::npos);
    for (auto key : {"mode", "recentre", "motion", "aim", "screen_width", "distance", "reach", "centre"})
        assert(ids.find(std::string("head.") + key) != std::string::npos);
    assert((ids.find("dlss.dlaa") != std::string::npos) == (jackson || latest));
    assert(ids.find("dlss.scale") != std::string::npos);
    assert((ids.find("dlss.model") != std::string::npos) == (jackson || latest));
    assert(ids.find("audio.master") != std::string::npos);
    assert((ids.find("dlss.mfg") != std::string::npos) == (jackson || latest));
    assert((ids.find("dlss.mfg_hz") != std::string::npos) == latest);
    assert((ids.find("dlss.neural") != std::string::npos) == neural);
    for (const auto id : {"original", "look", "blend", "style", "skin", "structure", "tone"})
        assert((ids.find(std::string("dlss.neural_") + id) != std::string::npos) == neural);
    assert(ids.find("dlss.prepare_mfg") == std::string::npos);
    auto metrics = receive();
    constexpr std::string_view label = R"("label":")";
    for (size_t pos = 0; (pos = metrics.find(label, pos)) != std::string::npos;) {
        pos += label.size();
        assert(metrics.find('"', pos) - pos <= 24);
    }
    unsigned count = 0;
    for (size_t pos = 0; (pos = metrics.find("\"kind\":", pos)) != std::string::npos; ++pos) ++count;
    assert(count == (jackson || latest ? 7u : 5u) + neural + (latest ? 5u : 0u));
    assert(metrics.find(MOD_ID ".head.eyes") != std::string::npos);
    for (const auto role : {"fps.base", "fps.generated", "fg.ratio", "fg.state", "frame.base.views"}) {
        const auto claim = std::string("\"roles\":[\"") + role + "\"]";
        auto pos = metrics.find(claim);
        assert((pos != std::string::npos) == latest);
        if (latest) assert(metrics.find(claim, pos + 1) == std::string::npos);
    }
    assert(metrics.find(MOD_ID ".output") != std::string::npos);
    assert(metrics.find(MOD_ID ".eyes") != std::string::npos);
    assert(metrics.find(MOD_ID ".graphics") != std::string::npos);
    assert((metrics.find(MOD_ID ".generation") != std::string::npos) == (jackson || latest));

    display::monitor = 1;
    settings::poll();
    assert(settings::get().enabled && settings::get().stereoMode == StereoMode::Auto);
    send(R"({"t":"set","seq":90,"values":{"stereo.enabled":{"text":"false"}}})");
    assert(receive().find("rejected") == std::string::npos);
    assert(!settings::get().enabled && settings::get().stereoMode == StereoMode::Disable);
    display::monitor = 0;
    settings::poll();
    send(R"({"t":"set","seq":91,"values":{"stereo.enabled":{"text":"true"}}})");
    assert(receive().find("rejected") == std::string::npos);
    assert(settings::get().enabled && settings::get().stereoMode == StereoMode::Enable);
    send(R"({"t":"set","seq":92,"values":{"stereo.enabled":{"text":"invalid"}}})");
    assert(receive().find("rejected") != std::string::npos && settings::get().enabled);
    send(R"({"t":"set","seq":93,"values":{"stereo.enabled":{"text":"auto"}}})");
    assert(receive().find("rejected") == std::string::npos);
    assert(!settings::get().enabled && settings::get().stereoMode == StereoMode::Auto);
    // A changed preference must survive even if its effective bit has not
    // changed. Returning to Auto resumes monitoring without a method switch.
    rewrite("[stereo]\nenabled=0\n");
    display::monitor = 1;
    settings::poll();
    assert(!settings::get().enabled && settings::get().stereoMode == StereoMode::Disable);
    rewrite("[stereo]\nenabled=true\nmethod=depth\n");
    assert(settings::get().enabled && !settings::get().independent);
    rewrite("[stereo]\nenabled=auto\nmethod=depth\n");
    assert(settings::get().enabled && !settings::get().independent);
    display::monitor = -1;
    settings::poll();
    assert(!settings::get().enabled && !settings::get().independent);
    rewrite("[stereo]\nenabled=auto\nmethod=cameras\n");
    assert(!settings::get().enabled && settings::get().independent);

    send(R"({"t":"set","seq":1,"values":{"stereo.enabled":{"text":"1"},"stereo.swap_eyes":{"text":"1"},"stereo.convergence":{"text":"NaN"}}})");
    auto ack = receive();
    assert(ack.find("\"rejected\":{\"stereo.convergence\"") != std::string::npos);
    assert(settings::get().enabled && settings::get().swapEyes && settings::get().convergence == 3.f);
    send(R"({"t":"set","seq":40,"values":{"stereo.method":{"text":"auto"}}})");
    assert(receive().find("rejected") != std::string::npos && settings::get().independent);
    send(R"({"t":"set","seq":41,"values":{"stereo.method":{"text":"depth"}}})");
    assert(receive().find("rejected") == std::string::npos && !settings::get().independent);
    settings::report(true);
    auto layout = receive();
    assert(layout.find("hsbs") != std::string::npos && layout.find("\"right_first\":true") != std::string::npos);
    settings::report(false);
    assert(receive().find("mono") != std::string::npos);

    send(R"({"t":"set","seq":5,"values":{"graphics.film_grain":{"text":"0"}}})");
    assert(receive().find("rejected") != std::string::npos && settings::get().filmGrain == -1.f);
    graphics::supported = true;
    send(R"({"t":"set","seq":6,"values":{"graphics.film_grain":{"text":"0"},"stereo.max_crossed":{"text":"0.015"}}})");
    assert(receive().find("rejected") == std::string::npos);
    assert(settings::get().filmGrain == 0.f && settings::get().maxCrossed == 0.015f);
    send(R"({"t":"set","seq":7,"values":{"comfort.camera_shake":{"text":"0"},"comfort.fov_scale":{"text":"1.1"}}})");
    assert(receive().find("rejected") != std::string::npos);
    assert(settings::get().cameraShake == 1.f && settings::get().fovScale == 1.f);
    comfort::supported = true;
    send(R"({"t":"set","seq":8,"values":{"comfort.camera_shake":{"text":"0"},"comfort.fov_scale":{"text":"1.1"}}})");
    assert(receive().find("rejected") == std::string::npos);
    assert(settings::get().cameraShake == 0.f && settings::get().fovScale == 1.1f);
    assert(settings::get().protectHud);
    send(R"({"t":"set","seq":9,"values":{"stereo.protect_hud":{"text":"0"}}})");
    assert(receive().find("rejected") == std::string::npos && !settings::get().protectHud);
    if (neural) {
        send(R"({"t":"set","seq":16,"values":{"dlss.neural":{"text":"1"}}})");
        assert(receive().find("Independent cameras") != std::string::npos && !settings::get().neural);
        send(R"({"t":"set","seq":81,"values":{"dlss.neural":{"text":"1"},"stereo.method":{"text":"cameras"}}})");
        assert(receive().find("neural runtime") != std::string::npos && !settings::get().neural);
        fg::neural = true;
        dlss::fgEnabled = true;
        send(R"({"t":"set","seq":82,"values":{"dlss.neural":{"text":"1"}}})");
        assert(receive().find("in-game frame generation") != std::string::npos && !settings::get().neural);
        dlss::fgEnabled = false;
        send(R"({"t":"set","seq":17,"values":{"dlss.neural":{"text":"1"}}})");
        assert(receive().find("rejected") == std::string::npos && settings::get().neural);
        send(R"({"t":"set","seq":83,"values":{"dlss.neural_look":{"text":"2"},"dlss.neural_blend":{"text":"0.55"},"dlss.neural_style":{"text":"0"},"dlss.neural_skin":{"text":"0"},"dlss.neural_tone":{"text":"0.25"},"dlss.neural_structure":{"text":"2"}}})");
        assert(receive().find("rejected") == std::string::npos);
        auto selected = settings::get();
        assert(selected.neuralLook == 2 && selected.neuralStrength() == .55f && selected.neuralStyle == 0 &&
               selected.neuralSkin == 0 && selected.neuralTone == .25f && selected.neuralStructure == 2);
        send(R"({"t":"set","seq":84,"values":{"dlss.neural_style":{"text":"3"},"dlss.neural_blend":{"text":"NaN"},"dlss.neural_structure":{"text":"2.1"},"dlss.neural_skin":{"text":"-0.5"}}})");
        assert(receive().find("rejected") != std::string::npos);
        selected = settings::get();
        assert(selected.neuralStyle == 0 && selected.neuralBlend == .55f && selected.neuralSkin == 0 && selected.neuralStructure == 2);
        send(R"({"t":"set","seq":18,"values":{"dlss.neural":{"text":"0"},"stereo.method":{"text":"depth"}}})");
        assert(receive().find("rejected") == std::string::npos && !settings::get().neural);
    }
    send(R"({"t":"set","seq":10,"values":{"dlss.dlaa":{"text":"1"},"audio.master":{"text":"0.4"}}})");
    assert(receive().find("rejected") != std::string::npos && !settings::get().dlaa && audio::master == 1.f);
    audio::supported = graphics::canRefresh = true;
    send(R"({"t":"set","seq":11,"values":{"dlss.dlaa":{"text":"1"},"audio.master":{"text":"0.4"},"audio.music":{"text":"0.75"},"audio.sfx":{"text":"0.25"},"audio.dialog":{"text":"0.8"},"audio.movie":{"text":"0"}}})");
    assert((receive().find("rejected") == std::string::npos) == (jackson || latest));
    assert(settings::get().dlaa == (jackson || latest));
    assert(audio::master == 0.4f && audio::music == 0.75f && audio::sfx == 0.25f && audio::dialog == 0.8f && audio::movie == 0.f);
    if (jackson || latest) {
        send(R"({"t":"set","seq":23,"values":{"dlss.scale":{"text":"2"}}})");
        assert(receive().find("Force DLAA") != std::string::npos && settings::get().requestedMode() == 6);
        send(R"({"t":"set","seq":12,"values":{"dlss.scale":{"text":"2"},"dlss.dlaa":{"text":"0"}}})");
    } else {
        send(R"({"t":"set","seq":34,"values":{"dlss.scale":{"text":"6"}}})");
        assert(receive().find("rejected") != std::string::npos && !settings::get().requestedMode());
        send(R"({"t":"set","seq":35,"values":{"dlss.scale":{"text":"2"}}})");
    }
    assert(receive().find("rejected") == std::string::npos && settings::get().requestedMode() == 2);
    send(R"({"t":"set","seq":24,"values":{"dlss.scale":{"text":"5"}}})");
    assert(receive().find("rejected") != std::string::npos && settings::get().requestedMode() == 2);
    send(R"({"t":"set","seq":28,"values":{"dlss.scale":{"text":"73"}}})");
    assert(receive().find("fixed DLSS") != std::string::npos && settings::get().requestedMode() == 2);
    graphics::fixed = true;
    for (int value : {32, 34, 49, 98, 101}) {
        send("{\"t\":\"set\",\"seq\":29,\"values\":{\"dlss.scale\":{\"text\":\"" + std::to_string(value) + "\"}}}");
        assert(receive().find("rejected") != std::string::npos && settings::get().requestedMode() == 2);
    }
    const auto now = GetTickCount64();
    for (int value : {33, 50, 73, 100}) {
        send("{\"t\":\"set\",\"seq\":30,\"values\":{\"dlss.scale\":{\"text\":\"" + std::to_string(value) + "\"}}}");
        assert(receive().find("rejected") == std::string::npos && settings::get().requestedMode() == value);
        assert(settings::get().scaleReadyAt >= now + 300);
    }
    send(R"({"t":"set","seq":31,"values":{"dlss.scale":{"text":"2"}}})");
    assert(receive().find("rejected") == std::string::npos && settings::get().requestedMode() == 2);
    assert(!settings::get().scaleReadyAt);
    rewrite("[dlss]\nscale=75\n");
    assert(settings::get().scale == 75);
    rewrite("[dlss]\nscale=43\n[graphics]\nfilm_grain=0.75\n");
    assert(!settings::get().scale && settings::get().filmGrain == 0.75f);
    send(R"({"t":"set","seq":33,"values":{"dlss.scale":{"text":"75"}}})");
    assert(receive().find("rejected") == std::string::npos);
    rewrite("[dlss]\nscale=43\n[graphics]\nfilm_grain=0.5\n");
    assert(settings::get().scale == 75 && settings::get().filmGrain == 0.5f);
    rewrite("[dlss]\nscale=45\n");
    assert(!settings::get().scale);
    if (jackson || latest) {
        send(R"({"t":"set","seq":26,"values":{"dlss.model":{"text":"1"}}})");
        assert((receive().find("rejected") == std::string::npos) == latest);
        assert(settings::get().model == (latest ? 1 : 0));
        send(R"({"t":"set","seq":27,"values":{"dlss.model":{"text":"0"}}})");
        assert(receive().find("rejected") == std::string::npos && !settings::get().model);
    }
    graphics::canRefresh = false;
    send(R"({"t":"set","seq":65,"values":{"stereo.enabled":{"text":"0"}}})");
    assert(receive().find("rejected") == std::string::npos);
    if (!jackson && latest) {
        send(R"({"t":"set","seq":13,"values":{"dlss.mfg":{"text":"3"}}})");
        assert(receive().find("rejected") != std::string::npos && !settings::get().mfg);
        fg::ready = true;
        send(R"({"t":"set","seq":21,"values":{"dlss.mfg_hz":{"text":"59"}}})");
        assert(receive().find("rejected") != std::string::npos && !settings::get().mfgHz);
        send(R"({"t":"set","seq":22,"values":{"dlss.mfg_hz":{"text":"240"}}})");
        assert(receive().find("rejected") == std::string::npos && settings::get().mfgHz == 240);
        fg::blocker = "Turn off HDR";
        send(R"({"t":"set","seq":25,"values":{"dlss.mfg":{"text":"6"}}})");
        assert(receive().find("Turn off HDR") != std::string::npos && !settings::get().mfg);
        fg::blocker = nullptr;
        send(R"({"t":"set","seq":14,"values":{"dlss.mfg":{"text":"6"}}})");
        assert(receive().find("rejected") == std::string::npos && settings::get().mfg == 6);
        send(R"({"t":"set","seq":15,"values":{"dlss.mfg":{"text":"0"}}})");
        assert(receive().find("rejected") == std::string::npos && !settings::get().mfg);
    }

    if (jackson) {
        send(R"({"t":"set","seq":2,"values":{"dlss.mfg":{"text":"4"},"dlss.model":{"text":"13"}}})");
        auto rejected = receive();
        assert(rejected.find("dlss.mfg") != std::string::npos && settings::get().mfg == 0);
        assert(settings::get().model == (latest ? 13 : 0));
        dlss::fgEnabled = true;
        dlss::limit = 6;
        send(R"({"t":"set","seq":19,"values":{"dlss.mfg":{"text":"6"}}})");
#ifdef STREAMLINE_214
        assert(receive().find("rejected") == std::string::npos && settings::get().mfg == 6);
        send(R"({"t":"set","seq":20,"values":{"dlss.mfg":{"text":"0"}}})");
        assert(receive().find("rejected") == std::string::npos && !settings::get().mfg);
#else
        assert(receive().find("rejected") != std::string::npos && !settings::get().mfg);
#endif
        dlss::limit = 3;
        dlss::scale = 73;
        send(R"({"t":"set","seq":32,"values":{"dlss.mfg":{"text":"3"}}})");
        assert(receive().find("named DLSS") != std::string::npos && settings::get().mfg == 0);
        dlss::scale = 0;
        send(R"({"t":"set","seq":3,"values":{"dlss.mfg":{"text":"4"}}})");
        assert(receive().find("rejected") != std::string::npos && settings::get().mfg == 0);
        send(R"({"t":"set","seq":4,"values":{"dlss.mfg":{"text":"3"}}})");
        assert(receive().find("rejected") == std::string::npos && settings::get().mfg == 3);
    }

    send(R"({"t":"set","seq":66,"values":{"stereo.enabled":{"text":"1"}}})");
    assert(receive().find("rejected") == std::string::npos);
    // Preserve the session-only stereo override on an unrelated file edit.
    rewrite("[stereo]\r\nenabled = auto\r\nseparation=0.04 ; larger\r\n[dlss]\r\ndlaa=1\r\n");
    auto s = settings::get();
    assert(s.enabled && s.swapEyes && s.separation == 0.04f && !s.dlaa);
    assert(!s.independent);
    assert(s.model == (jackson && latest ? 13 : 0) && s.mfg == (jackson ? 3 : 0));
    rewrite("[stereo]\nseparation=0.06\nconvergence=-99\n");
    assert(settings::get().separation == 0.04f && settings::get().convergence == 3.f);
    rewrite("[stereo]\nseparation=0.09\n");
    assert(settings::get().separation == 0.04f);
    rewrite("[graphics]\ndepth_of_field=2\nmotion_blur=0\nlens_flares=1\n");
    assert(settings::get().render[0] == 2 && settings::get().render[1] == 0 && settings::get().render[2] == 1);
    rewrite("[graphics]\ndepth_of_field=3\n");
    assert(settings::get().render[0] == 2);
    rewrite("[graphics]\ndepth_of_field=-1\n");
    assert(settings::get().render == graphics::followGame);

    // Preserve an older profile's explicit separation across a method edit.
    rewrite("[stereo]\nmethod=depth\nseparation=0.02\n");
    assert(!settings::get().independent && settings::get().separation == 0.02f);
    rewrite("[stereo]\nmethod=cameras\nseparation=0.02\n");
    assert(settings::get().independent && settings::get().separation == 0.02f);
    rewrite("[stereo]\nmethod=invalid\n");
    assert(settings::get().independent);
    rewrite("[stereo]\nmethod=depth\n");
    assert(!settings::get().independent && settings::get().separation == 0.006f);
    settings::report(true);
    assert(receive().find("hsbs") != std::string::npos);
    checkPairs(MOD_ID, settings::reportPair, settings::report);
    // Re-enter cameras after a legacy frame. No completed pair survives a
    // method switch, frame generation block, or transition through mono.
    send(R"({"t":"set","seq":63,"values":{"stereo.method":{"text":"cameras"}}})");
    expect({"\"seq\":63"});
    eyes::Frame frame{};
    frame.stereo = true;
    frame.pair = 20;
    settings::reportPair(frame, true);
    expect({"Half SBS, flat", "Waiting for both cameras"});
    dlss::sr = true;
    frame.eye = 1;
    settings::reportPair(frame, true);
    expect({"Pair 20 complete, reset requested"});
    // A resolution change between eyes can suppress a right-eye update.
    // The previous pair and its eye order remain on screen.
    frame.suppress = true;
    frame.swap = true;
    ++frame.pair;
    settings::reportPair(frame, true);
    expect({"Pair 20 complete, reset requested"});
    frame.suppress = false;
    dlss::split = true;
    settings::reportPair(frame, true);
    expect({"\"right_first\":true", "Pair 21 complete, split DLSS history"});
    dlss::incompatible = true;
    settings::reportPair({}, false, "Disable frame generation");
    expect({"\"layout\":\"mono\"", "Disable DLSS frame generation", "\"1\":\"Mono\""});
    dlss::incompatible = false;
    frame.eye = 0;
    ++frame.pair;
    settings::reportPair(frame, true);
    expect({"\"layout\":\"hsbs\"", "Half SBS, flat", "Waiting for both cameras"});
    dlss::sr = false;
    frame.eye = 1;
    settings::reportPair(frame, true);
    expect({"Pair 22 complete, no DLSS history"});
    send(R"({"t":"set","seq":64,"values":{"stereo.separation":{"text":"0"}}})");
    expect({"\"seq\":64"});
    settings::report(false);
    expect({"\"layout\":\"mono\"", "\"1\":\"Mono\"", "\"2\":\"Off\""});
    checkWindowView();
    std::puts(latest ? MOD_ID " latest settings passed" : MOD_ID " stock settings passed");
}
