#pragma once
#include <cstdint>
#include <cstring>

namespace graphics {
// Jackson's renderer consumes the same 0x164-byte display block at
// startup and on live changes. Give only this synchronous call a fixed
// target. The menu and the engine's saved display block retain the native
// dynamic target.
struct RenderScaleConfig {
    alignas(32) unsigned char copy[0x164];

    const unsigned char* select(const unsigned char* config, int mode) {
        if (!config || mode < 1 || mode > 4) return config;
        auto field = [config](unsigned offset) {
            std::uint32_t value;
            std::memcpy(&value, config + offset, sizeof value);
            return value;
        };
        auto target = field(0x50);
        if (field(0x114) != 1 || field(0x118) > 4 || !target || target > 480) return config;
        std::memcpy(copy, config, sizeof copy);
        std::memset(copy + 0x50, 0, sizeof target);
        return copy;
    }
};
}
