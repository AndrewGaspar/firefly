#pragma once
#include <windows.h>

namespace display {
// Present supplies the current game window. No compositor queries on its thread.
void window(HWND hwnd);
// Cached desktop fallback for Auto when Quiver gave no launch hint.
// -1 unknown, 0 ordinary display, 1 stereo display.
int stereo();
}
