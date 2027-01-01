#pragma once

namespace dlss {
// Called from the game's import patcher. Returns fn unchanged for unrelated APIs.
void* wrap(const char* name, void* fn, bool legacy);
void beforeEvaluate();
void beforePresent();
bool gameFrameGenerationEnabled();
unsigned maxFrameMultiplier(); // 0 until the runtime reports its limit
}
