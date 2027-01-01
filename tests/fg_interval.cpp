#include "../src/fg_interval.h"

#include <cassert>

int main() {
    using namespace std::chrono_literals;
    fg::PairInterval timing;
    assert(timing.update(24ms, 2) == 0ms);
    assert(timing.update(24ms, 2) == 0ms);
    assert(timing.update(24ms, 2) == 11640us);
    // One late frame must not trigger a lower output cadence.
    assert(timing.update(55ms, 2) == 11640us);
    assert(timing.update(24ms, 2) == 11640us);
    assert(timing.update(24ms, 4) == 5820us);
    assert(timing.update(200ms, 4) == 0ms);
    assert(timing.update(20ms, 4) == 0ms);
    assert(timing.update(20ms, 4) == 0ms);
    assert(timing.update(20ms, 4) == 4850us);
    assert(timing.update(20ms, 1) == 0ms);
    for (int i = 0; i < 30; ++i) {
        auto period = timing.update(51ms, 4, 15ms);
        if (i >= 2) assert(period == 7275us);
    }
    assert(timing.update(0ms, 4) == 0ms);
    for (int i = 0; i < 4; ++i) {
        auto period = timing.update(35ms, 2);
        if (i >= 2) assert(period == 14ms);
    }
}
