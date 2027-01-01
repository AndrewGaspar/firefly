#pragma once

namespace graphics {
// Jackson's internal renderer uses 2 for DLSS (1 in its menu).
// Game mode, DLAA and custom percentages keep their separate policies.
constexpr bool overrideDynamicScale(int mode, unsigned method) {
    return mode >= 1 && mode <= 4 && method == 2;
}
}
