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
}
