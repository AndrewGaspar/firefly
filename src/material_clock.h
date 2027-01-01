#pragma once
#include "eyes.h"
#include <cmath>

namespace eyes {
// The material builder rotates the previous shader time on every render.
// Retain its left-eye sample only until the matching frozen right render.
struct MaterialClock {
    uint64_t pair{}, number{}, ticks{};
    uintptr_t destination{};
    float current{}, previous{};

    bool update(const Frame &f, uintptr_t dst, uint64_t gameTicks, float dt,
                float now, float &before) {
        if (!f.stereo || f.reset || !f.pair || !dst || !std::isfinite(now) ||
            !std::isfinite(before))
            return false;
        if (!f.eye) {
            // Reject pauses, wraparound and cuts. The shader clock is a
            // float in seconds, with up to ~2 ms spacing near its wrap.
            const float step = now - before;
            if (before >= 0 && dt > 0 && dt < .3f && step > 0 && step < .3f &&
                std::abs(step - dt) <= .003f)
                *this = {f.pair, f.number, gameTicks, dst, now, before};
            else
                *this = {};
            return false;
        }
        if (f.eye != 1 || pair != f.pair || number + 1 != f.number ||
            destination != dst || gameTicks != ticks || dt != 0 ||
            current != now || before != now)
            return false;
        before = previous;
        *this = {};
        return true;
    }
};
} // namespace eyes
