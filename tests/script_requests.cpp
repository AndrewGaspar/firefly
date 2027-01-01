#include "../src/script_requests.h"
#include <array>
#include <cassert>
#include <limits>
#include <utility>

using namespace gameclock;

namespace {
constexpr uint64_t script = 0xddfe72214cfd44acULL;
constexpr float bad = std::numeric_limits<float>::quiet_NaN();
struct Step {
    eyes::Frame frame;
    bool eligible = true;
    std::array<RenderLayer, 2> layers{};

    Step(unsigned n) : frame{n, n/2+1, n%2, true} {
        auto& layer = layers[0];
        layer.id = script;
        layer.key = 77;
        layer.attack = .1f;
        layer.release = -1.f;
        layer.target = .625f;
        layer.request = frame.eye ? layer.target : 0.f;
    }
    RenderLayer* observe(ScriptRequests& policy) {
        return policy.observe(frame, layers, eligible);
    }
};

template<class Fault>
void rejects(Fault change) {
    for (unsigned phase = 1; phase <= 4; ++phase) {
        ScriptRequests policy;
        for (unsigned n = 1; n <= 4; ++n) {
            Step step(n);
            if (n == phase)
                change(step, step.layers.front());
            assert(step.observe(policy) == nullptr);
        }
    }
}
}

int main() {
    // Once established, a right-only request can recur across many pairs.
    // Reordering layers must not select the old index or another layer.
    ScriptRequests policy;
    for (unsigned n = 1; n <= 4000; ++n) {
        Step step(n);
        if (!(n%2))
            std::swap(step.layers[0], step.layers[1]);
        auto* pending = step.observe(policy);
        if (n < 4 || n%2) {
            assert(!pending);
            continue;
        }
        assert(pending == &step.layers[1]);
        assert(pending->request == 0 && pending->target == .625f);
        {
            ScopedRequest replay(pending);
            assert(pending->request == .625f);
            if (n % 4)
                pending->request = 0; // ordinary native consumption
            // Otherwise exercise an early return.
        }
        assert(pending->request == 0 && pending->target == .625f);
        assert(step.layers[0].request == 0);
    }

    Step release(4001);
    release.layers[0].request = 0;
    assert(!release.observe(policy));
    assert(!Step(4002).observe(policy));
    assert(!Step(4003).observe(policy));
    assert(!Step(4004).observe(policy));

    // Different requests and replacement layers survive the cleanup.
    Step entry(4);
    auto &layer = entry.layers[0];
    {
        ScopedRequest replay(&layer);
        layer.request = .2f;
    }
    assert(layer.request == .2f);
    layer.request = 0;
    {
        ScopedRequest replay(&layer);
        ++layer.key;
    }
    assert(layer.request == .625f);

    rejects([](Step& s, auto&) { s.eligible = false; });
    rejects([](Step& s, auto&) { ++s.frame.number; });
    rejects([](Step& s, auto&) { ++s.frame.pair; });
    rejects([](Step& s, auto&) { s.frame.eye ^= 1; });
    rejects([](Step& s, auto&) { s.frame.reset = true; });
    rejects([](Step& s, auto&) { s.frame.retired = true; });
    rejects([](Step& s, auto&) { s.frame.stereo = false; });
    rejects([](Step& s, auto& l) { s.layers[1] = l; });
    rejects([](Step&, auto& l) { ++l.id; });
    rejects([](Step&, auto& l) { ++l.key; });
    rejects([](Step&, auto& l) { l.target = .5f; });
    rejects([](Step&, auto& l) { l.request = .75f; });
    rejects([](Step&, auto& l) { l.request = bad; });
    rejects([](Step&, auto& l) { l.attack = .2f; });
    rejects([](Step&, auto& l) { l.attack = bad; });
    rejects([](Step&, auto& l) { l.release = 0; });
}
