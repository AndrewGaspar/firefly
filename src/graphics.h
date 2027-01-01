#pragma once

namespace graphics {
void init();
bool available();
bool canRefreshDlss();
// False until the game publishes a render snapshot with FG off.
bool nativeFgDisabled();
bool fixedDlss();
bool fsrFrameGeneration();
}
