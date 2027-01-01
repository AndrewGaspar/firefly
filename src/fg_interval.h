#pragma once

#include <algorithm>
#include <array>
#include <chrono>

namespace fg {
// A measured render pair contributes one complete group of physical flips.
// Keep a small margin for variation so waiting never tries to catch up to
// a missed deadline. Ignore isolated hitches and the first cold evaluation.
struct PairInterval {
    using Duration = std::chrono::nanoseconds;
    std::array<Duration, 3> samples{};
    unsigned next{};
    Duration smooth{};

    Duration update(Duration cycle, unsigned multiplier) {
        using namespace std::chrono;
        if (multiplier < 2 || cycle <= Duration::zero() || cycle >= milliseconds(80)) {
            *this = {};
            return {};
        }
        samples[next++] = cycle;
        next %= samples.size();
        auto sorted = samples;
        std::sort(sorted.begin(), sorted.end());
        if (sorted.front() == Duration{}) return {};
        Duration median = sorted[1];
        if (smooth == Duration{}) smooth = median;
        smooth += (median - smooth) / 4;
        return std::min(Duration(milliseconds(12)), smooth * 97 / (100 * multiplier));
    }
};
}
