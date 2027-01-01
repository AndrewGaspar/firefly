#pragma once
#include "eyes.h"
#include <cmath>

namespace eyes {
// Camera validation may retire a view after the scheduler held its clocks.
// Retain the clock identity separately until that render job consumes it.
struct AmbientClock {
    uint64_t number{}, pair{};
    unsigned eye{};
    uint64_t time{};
    int64_t ticks{};
    float dt{}, gameDt{};
    bool prepared{};

    bool matches(const Frame& f) const {
        return pair && number == f.number && pair == f.pair && eye == f.eye;
    }

    bool heldAfter(const AmbientClock& left, const Frame& job) const {
        return prepared && left.prepared && matches(job) && !job.retired &&
               eye == 1 && left.eye == 0 &&
               left.number + 1 == number && left.pair == pair && left.time == time &&
               left.ticks > 0 && left.dt > 0 && left.dt < 1 &&
               ticks == 0 && dt == 0 && gameDt == 0;
    }
};

inline bool invalidAmbientStep(float dt, float target, float value, float velocity, float strength) {
    return dt == 0 && !std::isfinite(target) && std::isfinite(value) &&
           std::isfinite(velocity) && std::isfinite(strength);
}
} // namespace eyes
