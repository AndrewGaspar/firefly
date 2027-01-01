#pragma once
#include <cstdint>

namespace fg {
// Cumulative within one epoch. Sample a difference only when epochs match.
// Physical includes repeated pairs. Generated counts direct interpolation
// only and is committed together with the real image closing each group.
struct PresentationCounts {
    std::uint64_t base{}, generated{}, physical{}, epoch{};
    bool stereo{}, direct{}, nativeGeneration{};
};
PresentationCounts presentationCounts();
}
