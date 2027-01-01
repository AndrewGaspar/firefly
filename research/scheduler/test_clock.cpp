// No game, GPU or Windows toolchain required.
#include "../../src/clock_step.h"
#include <cassert>

namespace {
using gameclock::PairClock;
using gameclock::Tick;

constexpr float step = 1.f / 256;
constexpr auto left = eyes::Frame{4, 1, 0, true};
constexpr auto right = eyes::Frame{5, 1, 1, true};

void run(PairClock &clock, eyes::Frame frame, float input, float expected) {
    clock.begin(frame.number, frame);
    for (unsigned i = 0; i < PairClock::slots; ++i) {
        const auto dt = clock.step(frame.number, i, (i + 1) * input);
        assert(dt == (i + 1) * expected);
        clock.advanced(i, 100 + i, dt);
    }
    assert(clock.prepared(frame.number, 101, expected * 2, 103, expected * 4) == frame.stereo);
}

PairClock pair() {
    PairClock c;
    run(c, left, step, step);
    run(c, right, step, 0);
    return c;
}
}

int main() {
    // Vary every clock and per-frame input. A right tick costs no time.
    auto c = pair();
    run(c, {6, 2, 0, true}, 2 * step, 3 * step);
    run(c, {7, 2, 1, true}, 2 * step, 0);
    run(c, {8}, step, 3 * step); // live switch off still pays the held interval
    run(c, {9}, step, step);
    c = pair();
    run(c, {7, 2, 0, true}, step, step); // discontinuity
    c = pair();
    run(c, {6, 2, 0, true}, 0, 0); // explicit pause
    run(c, {7, 2, 1, true}, 0, 0);
    run(c, {8, 3, 0, true}, step, step);

    // An unpaired right must not freeze a game tick.
    c = {};
    c.begin(5, right);
    assert(c.step(5, 0, step) == step && !c.valid);
    run(c, left, step, step);
    c.begin(5, {5, 2, 1, true});
    assert(c.step(5, 0, step) == step && !c.valid);

    // A clock jump during loading cancels the pair. Finish all slots with
    // the same step to avoid partially applying the hold.
    run(c, left, step, step);
    c.begin(5, right);
    for (unsigned i = 0; i < PairClock::slots; ++i) {
        assert(c.step(5, i, step) == 0);
        c.advanced(i, i == 2 ? 999 : 100 + i, 0);
    }
    assert(!c.prepared(5, 101, 0, 103, 0));

    // Incomplete loops and stale copied clocks never validate.
    c.begin(4, left);
    c.step(4, 1, step);
    assert(!c.prepared(4, 101, step, 103, step));
    c = pair();
    assert(!c.prepared(5, 102, 0, 103, 0));
    c = pair();
    assert(!c.prepared(5, 101, 0, 103, step));
}
