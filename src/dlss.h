#pragma once
#include "eyes.h"

namespace dlss {
// Called from the game's import patcher. Returns fn unchanged for unrelated APIs.
void* wrap(const char* name, void* fn, bool legacy);
void beforeEvaluate(const eyes::Frame& frame = eyes::render());
void beforePresent();
bool resetHistory(bool gameCut = false, const eyes::Frame& frame = eyes::render());
bool independentHistory(); // last stereo NGX evaluation used a distinct feature per eye
// Call only as the engine enters its native reallocation path.
void reconfigureMode(int mode, int preset);
int configuredMode();
bool supportsCustomScale(int percent);
int appliedScale(); // 0 for the game's size and named modes
bool matchesCustomExtent(int percent, unsigned width, unsigned height);
void reconfigure(bool dlaa, int preset);
// Part I only, after the engine has drained its rendering queues.
bool freeLegacyResources();
bool configuredDlaa();
int configuredModel();
// Successful Streamline options and application hints. The driver can
// still override a preset.
bool superResolutionActive();
int appliedMode();
bool appliedDlaa();
int appliedModel();
float presentationRatio(); // physical DXGI calls per DLSS evaluation
bool gameFrameGenerationEnabled();
bool stereoCompatible(); // false for active or unconfirmed DLSS-G state
unsigned maxFrameMultiplier(); // 0 until the runtime reports its limit
}
