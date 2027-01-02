#pragma once
#include "render_options.h"
#include <cstdint>

namespace eyes { struct Frame; }

namespace settings {
enum class StereoMode { Auto, Enable, Disable };
struct Settings {
    StereoMode stereoMode = StereoMode::Auto;
    bool enabled = false;  // effective for this display, consumed by all render paths
    bool independent = true;
    float separation = 0.006f;
    float convergence = 3.0f;
    float maxCrossed = 0.02f;
    bool swapEyes = false;
    bool protectHud = true;
    bool headTracking = false;
    bool holdAim = true;
    float headMotion = 1.f;
    // Public head settings use millimetres, the camera consumes metres.
    float headReach = 0.2f;
    float panelWidth = 0.597f;
    float seatDistance = 0.6f;
    float headCentre[3]{};  // x right, y up, z toward the viewer (0 = seatDistance)
    bool dlaa = false;
    int scale = 0; // 0 game, 1–4 or 6 fixed modes, 33–100 percent
    uint64_t scaleReadyAt = 0;
    int requestedMode() const { return dlaa ? 6 : scale; }
    int model = 0; // 0 game, 1 recommended per mode, 10–13 force J–M
    int mfg = 0;
    int mfgHz = 0;
    bool prepareMfg = false;
    // Prepared generation uses its own handles and waits for matching
    // guide sizes. The game's generator still blocks resolution changes.
    bool generationBlocksRefresh() const {
        return mfg > 1 && !prepareMfg;
    }
    bool neural = false;
    int neuralLook = 0;       // 0 subtle, 1 balanced, 2 full
    float neuralBlend = 1.f;  // fraction of the selected look
    bool neuralOriginal = false;
    float neuralStrength() const { return neuralOriginal ? 0.f : neuralBlend; }
    int neuralStyle = 1;      // 0 A, 1 B, 2 C
    float neuralSkin = -1.f;
    float neuralTone = -1.f;
    float neuralStructure = -1.f;
    float filmGrain = -1.0f;
    float chromaticAberration = -1.0f;
    float lensDirt = -1.0f;
    float cameraShake = 1.0f;
    float fovScale = 1.0f;
    float audioMaster = 1.0f;
    float audioSfx = 1.0f;
    float audioMusic = 1.0f;
    float audioDialog = 1.0f;
    float audioMovie = 1.0f;
    graphics::Overrides render = graphics::followGame;
    unsigned graphicsRevision = 0;
};

// init once at mod startup. poll before rendering, report the submitted
// packing afterward. get returns a consistent snapshot on any thread.
void init();
void poll();
Settings get();
void reportSyncOverride(bool applied);
// Call for depth reprojection and mono. Camera rendering reports once per
// eye, with the actual output layout and the reason for any missing pair.
void report(bool stereoActive);
void reportPair(const eyes::Frame& frame, bool packed, const char* issue = nullptr);
}
