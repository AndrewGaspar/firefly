#pragma once
#include "clock_step.h"

namespace gameclock {
// The renderer ignores immediate script releases for one tick after a pause.
// A paired render inserts a held tick after every simulation update. Detect
// precisely that transition, without touching the simulation's pause state.
class RendererPause {
    uintptr_t source{};
    Tick number{}, pair{}, time{};
    float delta{};
    bool held{};

public:
    bool update(const PairClock& clock, uintptr_t slot, Tick now, float dt, float previous) {
        const auto& f = clock.current;
        const bool complete = slot && clock.valid && f.stereo && !f.retired &&
                              clock.visited == (1u << PairClock::slots) - 1 &&
                              clock.leftTime[1] == now;
        const bool next = complete && slot == source && f.number == number + 1;
        const bool advancing = complete && !clock.holding && f.eye == 0 && dt > 0 && dt < 1;
        const bool resume = next && advancing && held && previous == 0 && now > time;
        held = next && clock.holding && f.eye == 1 && f.pair == pair && delta > 0 &&
               previous == delta && dt == 0 && now == time &&
               clock.deferred[1] > 0 && clock.deferred[1] < 1;
        source = slot;
        number = f.number;
        pair = f.pair;
        time = now;
        delta = advancing ? dt : 0;
        return resume;
    }
};
} // namespace gameclock
