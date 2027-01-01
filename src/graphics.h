#pragma once

namespace graphics {
void init();
bool available();
// Part I only. False until the game publishes a render snapshot with FG off.
bool nativeFgDisabled();
}
