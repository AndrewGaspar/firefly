#pragma once

namespace dlss {
// Called from the game's import patcher. Returns fn unchanged for unrelated APIs.
void* wrap(const char* name, void* fn, bool legacy);
void beforeEvaluate();
void beforePresent();
// Call only as the engine enters its native reallocation path.
void reconfigure(bool dlaa, int preset);
// Part I only, after the engine has drained its rendering queues.
bool freeLegacyResources();
bool configuredDlaa();
int configuredModel();
// Successful Streamline options and application hints. The driver can
// still override a preset. The count is since the game's previous query.
bool superResolutionActive();
bool appliedDlaa();
int appliedModel();
unsigned lastPresentedCount();
float presentationRatio(); // physical DXGI calls per DLSS evaluation
bool gameFrameGenerationEnabled();
unsigned maxFrameMultiplier(); // 0 until the runtime reports its limit
}
