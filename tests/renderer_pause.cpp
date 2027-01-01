#include "../src/renderer_pause.h"
#include <cassert>
#include <limits>

namespace {
using namespace gameclock;
constexpr float delta = .016f;
constexpr uintptr_t slot = 0x1000;

struct Frame {
    eyes::Frame tag;
    Tick time;
    float dt, prior;
    uintptr_t address = slot;
    float input = delta;
    bool valid = true;
    unsigned visited = (1u << PairClock::slots) - 1;
    Tick copy = 0;

    bool apply(RendererPause& policy) const {
        PairClock state;
        state.current = tag;
        state.valid = valid;
        state.holding = tag.eye == 1;
        state.visited = visited;
        state.leftTime[1] = copy ? copy : time;
        state.deferred[1] = input;
        return policy.update(state, address, time, dt, prior);
    }
};

constexpr Frame left{{1, 1, 0, true}, 10, delta, 0};
constexpr Frame right{{2, 1, 1, true}, 10, 0, delta};
constexpr Frame next{{3, 2, 0, true}, 20, delta, 0};
constexpr float nanValue = std::numeric_limits<float>::quiet_NaN();

bool releases(Frame a, Frame b, Frame c) {
    RendererPause policy;
    assert(!a.apply(policy));
    assert(!b.apply(policy));
    return c.apply(policy);
}
}

int main() {
    assert(releases(left, right, next));
    // Native pauses before or after a hold must keep the normal pause check.
    for (float dt : {0.f, -delta, 1.f, nanValue}) {
        auto a = left, b = right, c = next;
        a.dt = b.prior = dt;
        assert(!releases(a, b, next));
        b = right;
        b.input = dt;
        assert(!releases(left, b, next));
        c.dt = dt;
        assert(!releases(left, right, c));
    }
    // Invalid snapshots, camera switches and jumps cannot be mistaken for
    // the second half of a moving stereo pair.
    auto reject = [](auto change) {
        auto a = left, b = right, c = next;
        change(a);
        change(b);
        change(c);
        assert(!releases(a, right, next));
        assert(!releases(left, b, next));
        assert(!releases(left, right, c));
    };
    reject([](Frame& f) { f.tag.stereo = false; });
    reject([](Frame& f) { f.tag.retired = true; });
    reject([](Frame& f) { f.valid = false; });
    reject([](Frame& f) { f.visited >>= 1; });
    reject([](Frame& f) { f.address += 0x78; });
    reject([](Frame& f) { f.copy = 99; });
    reject([](Frame& f) { ++f.tag.number; });
    auto b = right;
    b.tag.pair++;
    assert(!releases(left, b, next));
    b = right;
    b.dt = delta;
    assert(!releases(left, b, next));
    b = right;
    b.prior = 0;
    assert(!releases(left, b, next));
    auto c = next;
    c.time = right.time;
    assert(!releases(left, right, c));
    c = next;
    c.prior = delta;
    assert(!releases(left, right, c));
}
