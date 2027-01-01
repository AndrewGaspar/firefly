#include <initializer_list>
#include "../src/flip_policy.h"
#include "../src/eye_camera.h"
#include "../src/pairing.h"
#include <cassert>

int main() {
    using namespace stereo;
    constexpr eyes::Frame left{100, 20, 0, true, false};
    constexpr eyes::Frame right{101, 20, 1, true, false};
    constexpr eyes::Frame following{102, 21, 0, true, false};
    constexpr flip::Policy cameras{true, true, true, true};
    constexpr flip::Policy unavailable{true, false, true, true};
    constexpr flip::Policy legacy{true, true, true, false};
    constexpr flip::Policy mono{true, true, false, false};
    constexpr flip::Policy partial{true, false, false, false};
    constexpr flip::Policy neuralMono{false, false, false, false};
    constexpr flip::Policy neuralCameras{false, false, true, true};

    // Auto detection and explicit changes share the effective on/off
    // path. A disable can race either eye and can be reversed while
    // old camera frames are still in flight.
    eyes::Sequence sequence;
    Pairing queue;
    auto a = sequence.begin(1, false, .006f, 3.f);
    auto b = sequence.begin(2, true, .005f, 2.f);
    assert(a.reset && b.reset && b.eye == 1 && !b.swap && a.pair == b.pair);
    assert(queue.next(sequence.present(a)).action == Action::flat);
    sequence.disable();
    auto pending = sequence.present(b);
    assert(pending.stereo && pending.retired && pending.pair == a.pair);
    assert(!mono.allowGeneration(pending, false));
    assert(queue.next(pending).action == Action::flat);
    assert(!cameras.completed(pending, true, false));
    assert(mono.allowGeneration(sequence.present({3}), false));
    auto abandoned = sequence.begin(4, false, .006f, 3.f);
    sequence.disable();
    auto fresh = sequence.begin(5, true, .006f, 3.f);
    assert(fresh.stereo && fresh.reset && fresh.eye == 0 && fresh.pair > abandoned.pair);
    assert(sequence.present(abandoned).retired && !sequence.present(fresh).retired);
    assert(queue.next(sequence.present(abandoned)).action == Action::flat);
    assert(queue.next(sequence.present(fresh)).action == Action::flat);
    auto restored = sequence.begin(6, false, .006f, 3.f);
    assert(restored.eye == 1 && restored.swap && restored.reset);
    assert(queue.next(sequence.present(restored)).action == Action::pair);
    assert(!sequence.begin(7, false, .006f, 3.f).reset);

    Pairing history;
    const auto first = history.next(left);
    assert(first.action == Action::flat);
    assert(!cameras.completed(left, false, false));
    assert(!cameras.allowGeneration(left, false));
    const auto complete = history.next(right);
    assert(complete.action == Action::pair);
    assert(cameras.completed(right, true, false));
    assert(cameras.allowGeneration(right, true));
    assert(!cameras.completed(right, false, false));
    assert(!cameras.completed(right, true, true));
    auto resized = right;
    resized.suppress = true;
    assert(!cameras.completed(resized, true, false));
    assert(!cameras.allowGeneration(resized, true));
    assert(!mono.allowGeneration(resized, false));
    assert(!cameras.completed({}, true, false));
    assert(!unavailable.allowGeneration(right, true));
    assert(!legacy.completed(right, true, false));
    assert(!legacy.allowGeneration({}, false));
    assert(!mono.allowGeneration(right, false));
    assert(!partial.allowGeneration({}, false));
    assert(mono.allowGeneration({}, false));
    assert(neuralMono.allowGeneration({}, false));
    assert(!neuralMono.allowGeneration(right, true));
    assert(!neuralCameras.allowGeneration(right, true));
    assert(history.next(following).action == Action::repeat);
    for (bool held : {false, true}) {
        assert(!cameras.completed(following, true, held));
        assert(!cameras.allowGeneration(following, false));
    }

    // Jackson uses two buffers, Firefly three. Exercise both chain phases
    // across live multiplier changes, always with two real eye renders.
    for (unsigned count : {2u, 3u, 4u}) {
        for (unsigned start = 0; start < count; ++start) {
            unsigned logical = start, physical = start, outputs = 0, inputs = 0;
            for (unsigned multiplier : {1u, 2u, 3u, 4u, 5u, 6u, 1u}) {
                for (unsigned eye = 0; eye < 2; ++eye) {
                    const auto& frame = eye ? right : left;
                    if (cameras.completed(frame, true, !eye)) {
                        for (unsigned j = 0; j < multiplier; ++j) {
                            physical = flip::next(physical, count);
                            ++outputs;
                        }
                    }
                    logical = flip::next(logical, count);
                    ++inputs;
                    assert(logical == (start + inputs) % count);
                    assert(physical == (start + outputs) % count);
                }
            }
            assert(inputs == 14 && outputs == 22);
        }
    }
}
