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

    Duration update(Duration cycle, unsigned multiplier, Duration render = {}) {
        using namespace std::chrono;
        if (multiplier < 2 || cycle <= Duration::zero() || cycle >= milliseconds(80)) {
            *this = {};
            return {};
        }
        // Synchronous 3x+ can pay an entire extra flip on the calling
        // thread. The gap between the last flip and the next generation
        // is one eye's render budget on that path. Do not count previous
        // pacing waits as extra work available for interpolation.
        if (multiplier >= 3 && render > Duration{})
            cycle = std::min(cycle, render * 2);
        samples[next++] = cycle;
        next %= samples.size();
        auto sorted = samples;
        std::sort(sorted.begin(), sorted.end());
        if (sorted.front() == Duration{}) return {};
        Duration median = sorted[1];
        if (smooth == Duration{}) smooth = median;
        smooth += (median - smooth) / 4;
        auto ceiling = milliseconds(multiplier == 2 ? 14 : 12);
        return std::min(Duration(ceiling), smooth * 97 / (100 * multiplier));
    }
};
}
