#pragma once
#include "render_options.h"
#include <cstdint>

namespace settings {
struct Settings {
    bool enabled = false;
    float separation = 0.02f;
    float convergence = 3.0f;
    float maxCrossed = 0.02f;
    bool swapEyes = false;
    bool protectHud = true;
    bool dlaa = false;
    int scale = 0; // 0 game, 1–4 or 6 fixed modes, 33–100 percent
    uint64_t scaleReadyAt = 0;
    int requestedMode() const { return dlaa ? 6 : scale; }
    int model = 0; // 0 game, 1 recommended per mode, 10–13 force J–M
    int mfg = 0;
    int mfgHz = 0;
    bool prepareMfg = false;
    bool neural = false;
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
void report(bool stereoActive);
}
