#include "../src/ambient_clock.h"
#include <cassert>
#include <limits>

using namespace eyes;
constexpr float bad = std::numeric_limits<float>::quiet_NaN();
constexpr float inf = std::numeric_limits<float>::infinity();

int main() {
    Frame job{13, 4, 1, true};
    AmbientClock left{12, 4, 0, 99, 34000000000, .026f, .026f, true};
    AmbientClock right{13, 4, 1, 99, 0, 0, 0, true};
    assert(right.heldAfter(left, job));
    // World pause with an advancing renderer still needs the right-eye hold.
    left.gameDt = 0;
    assert(right.heldAfter(left, job));
    // Camera retirement may follow a verified hold. A rejected clock has
    // no prepared sample, while a retired render job is never eligible.
    job.stereo = false;
    assert(right.heldAfter(left, job));
    auto reject = [&](auto change) {
        auto a = left, b = right;
        auto f = job;
        change(a, b, f);
        assert(!b.heldAfter(a, f));
    };
    reject([](auto& a, auto&, auto&) { a.prepared = false; });
    reject([](auto&, auto& b, auto&) { b = {}; });
    reject([](auto&, auto& b, auto&) { b.prepared = false; });
    reject([](auto&, auto&, auto& f) { f.retired = true; });
    reject([](auto&, auto&, auto& f) { f.number += 32; });
    reject([](auto&, auto&, auto& f) { f.pair++; });
    reject([](auto&, auto&, auto& f) { f.eye = 0; });
    reject([](auto& a, auto&, auto&) { a.eye = 1; });
    reject([](auto& a, auto&, auto&) { a.number++; });
    reject([](auto& a, auto&, auto&) { a.pair++; });
    reject([](auto& a, auto&, auto&) { a.time++; });
    reject([](auto& a, auto&, auto&) { a.ticks = 0; });
    reject([](auto& a, auto&, auto&) { a.dt = 0; });
    reject([](auto& a, auto&, auto&) { a.dt = bad; });
    reject([](auto&, auto& b, auto&) { b.ticks++; });
    reject([](auto&, auto& b, auto&) { b.dt = .01f; });
    reject([](auto&, auto& b, auto&) { b.gameDt = .01f; });

    assert(invalidAmbientStep(0, bad, .32f, -1.2f, 4.f));
    assert(invalidAmbientStep(0, inf, 0, 0, 4.f));
    assert(!invalidAmbientStep(.01f, bad, 0, 0, 4.f));
    assert(!invalidAmbientStep(0, .1f, 0, 0, 4.f));
    assert(!invalidAmbientStep(0, bad, bad, 0, 4.f));
    assert(!invalidAmbientStep(0, bad, 0, inf, 4.f));
    assert(!invalidAmbientStep(0, bad, 0, 0, bad));
}
