#pragma once
#include <array>
#include <cstdint>
#include <cstring>

namespace graphics {
// Offsets into the renderer's copied display settings, not the game's
// persistent configuration. A one-byte field may be adjacent to another flag.
struct RenderOption {
    const char* id;
    unsigned part1, part2;
    int maximum;
    bool flag = false;

    int apply(unsigned char* frame, bool first, int requested) const {
        auto* field = frame + (first ? part1 : part2);
        int32_t original = 0;
        auto size = flag ? 1u : sizeof original;
        std::memcpy(&original, field, size);
        if (original < 0 || original > maximum) return -1;
        if (requested >= 0 && requested <= maximum && requested != original)
            std::memcpy(field, &requested, size);
        return original;
    }
};

inline constexpr RenderOption renderOptions[] = {
    {"graphics.depth_of_field",   0x244, 0x234, 2},
    {"graphics.motion_blur",      0x24c, 0x23c, 4},
    {"graphics.lens_flares",      0x268, 0x258, 2},
    {"graphics.contact_shadows",  0x21c, 0x204, 4},
    {"graphics.dynamic_shadows",  0x218, 0x200, 1, true},
    {"graphics.reflections",      0x22a, 0x212, 1, true},
    {"graphics.cloud_reflections",0x23c, 0x224, 1, true},
    {"graphics.half_res_bloom",   0x254, 0x244, 1, true},
};
using Overrides = std::array<int, std::size(renderOptions)>;
inline constexpr Overrides followGame = [] {
    Overrides defaults;
    defaults.fill(-1);
    return defaults;
}();
}
