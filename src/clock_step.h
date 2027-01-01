#pragma once
#include "eyes.h"
#include <array>
#include <cmath>

namespace gameclock {
using Tick = uint64_t;

// These are independent inputs. In particular, the game and wall clocks
// can receive different deltas even on a running, unpaused scene.
struct PairClock {
    static constexpr unsigned slots = 10;
    eyes::Frame current{};
    std::array<Tick, slots> leftTime{};
    std::array<float, slots> deferred{};
    unsigned visited{};
    bool valid{}, leftReady{}, holding{};

    void begin(Tick number, eyes::Frame next) {
        const bool adjacent = current.number + 1 == number;
        if (!adjacent)
            deferred.fill(0.f);
        valid = next.stereo && next.number == number && next.eye <= 1 &&
                (!next.eye || (leftReady && adjacent && current.eye == 0 && current.pair == next.pair));
        current = next;
        holding = valid && next.eye == 1;
        visited = 0;
        leftReady = false;
    }

    float step(Tick number, unsigned i, float delta) {
        if (number != current.number || visited != (1u << i) - 1) {
            valid = holding = false;
            deferred.fill(0.f);
        }
        visited |= 1u << i;
        if (holding) {
            deferred[i] = delta;
            return 0.f;
        }
        // Pay the skipped interval once, including on a live switch to mono.
        // Keep native pauses, invalid values and long discontinuities intact.
        const float prior = deferred[i];
        deferred[i] = 0.f;
        if (std::isfinite(delta) && delta > 0 && prior > 0 && prior < 1)
            delta += prior;
        return delta;
    }

    void advanced(unsigned i, Tick now, float dt) {
        if (!valid)
            return;
        if (!holding)
            leftTime[i] = now;
        else if (dt != 0.f || now != leftTime[i])
            // Finish the entire clock loop with the same hold decision even
            // when a scene change makes this pair unsafe to present.
            valid = false;
    }

    bool prepared(Tick number, Tick time, float dt, Tick other, float otherDt) {
        constexpr unsigned all = (1u << slots) - 1;
        valid = valid && visited == all && number == current.number &&
                time == leftTime[1] && other == leftTime[3] &&
                (!holding || (dt == 0.f && otherDt == 0.f));
        leftReady = valid && !holding;
        return valid;
    }
};
}
