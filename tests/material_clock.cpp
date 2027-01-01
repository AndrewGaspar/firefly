#include "../src/material_clock.h"
#include <cassert>
#include <limits>

using namespace eyes;
constexpr Frame left{101, 9, 0, true}, right{102, 9, 1, true};

int main() {
    constexpr float nan = std::numeric_limits<float>::quiet_NaN();
    auto setup = [](float previous = 23.96875f, float dt = .03125f, Frame f = left) {
        MaterialClock state;
        float value = previous;
        assert(!state.update(f, 123, 300, dt, 24.f, value));
        assert(value == previous || (std::isnan(previous) && std::isnan(value)));
        return state;
    };
    auto skip = [](MaterialClock state, Frame f = right, uintptr_t dst = 123,
                   uint64_t tick = 300, float dt = 0, float now = 24.f, float prior = 24.f) {
        float value = prior;
        assert(!state.update(f, dst, tick, dt, now, value));
        assert(value == prior || (std::isnan(prior) && std::isnan(value)));
    };

    auto sample = setup();
    float value = 24.f;
    assert(sample.update(right, 123, 300, 0, 24.f, value));
    assert(value == 23.96875f);
    skip(sample); // consume once
    skip({}); // right before left
    skip(setup(), {102, 9, 1, false});
    skip(setup(), {102, 9, 1, true, true});
    skip(setup(), {103, 9, 1, true});
    skip(setup(), {102, 10, 1, true});
    skip(setup(), right, 456);
    skip(setup(), right, 123, 301);
    skip(setup(), right, 123, 300, .001f);
    skip(setup(), right, 123, 300, 0, 25, 25);
    skip(setup(), right, 123, 300, 0, 24, 23);
    skip(setup(), right, 123, 300, 0, nan);
    skip(setup(), right, 123, 300, 0, 24, nan);
    skip(setup(23.96875f, .03125f, {101, 9, 0, true, true}));
    skip(setup(24, 0)); // paused
    skip(setup(28799)); // clock wrapped
    skip(setup(23.95f)); // step inconsistent with game clock
    skip(setup(23.5f, .5f)); // long stall
    skip(setup(nan));
    skip(setup(23.96875f, nan));
}
