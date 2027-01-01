#pragma once

#include "presentation_counts.h"
#include <chrono>
#include <optional>

namespace fg {
// Quiver's fallback gauges need the same time window for all three rates.
// Sample one snapshot per Present, including when the Present thread changes.
class PresentationRates {
public:
    using Clock = std::chrono::steady_clock;
    struct Sample {
        double base{}, generated{}, ratio{};
    };

    std::optional<Sample> update(const PresentationCounts& now, Clock::time_point time) {
        const auto duration = time - start;
        // A native generator presents outside the mod's observation. Stop
        // publishing instead of feeding partial counts to Quiver as 1x.
        const bool restart = !tracking || now.nativeGeneration || now.epoch != last.epoch ||
                             now.direct != last.direct || now.stereo != last.stereo ||
                             now.base < last.base || now.generated < last.generated ||
                             duration < Clock::duration::zero() || duration >= std::chrono::seconds(1);
        if (!restart && duration < std::chrono::milliseconds(300)) return {};
        const auto before = last;
        last = now;
        start = time;
        tracking = !now.nativeGeneration;
        if (restart || now.base == before.base) {
            // Repeats and held eyes are neither completed frames nor
            // generated ones. Clear the badge once, then let gauges expire.
            if (!active) return {};
            active = false;
            return Sample{};
        }
        const double seconds = std::chrono::duration<double>(duration).count();
        const auto base = double(now.base - before.base);
        const auto generated = now.direct ? double(now.generated - before.generated) : 0.;
        active = generated > 0;
        return Sample{base / seconds, generated / seconds, 1. + generated / base};
    }

private:
    PresentationCounts last{};
    Clock::time_point start{};
    bool tracking{}, active{};
};
}
