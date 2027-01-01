#include "../src/presentation_meter.h"
#include <cassert>
#include <thread>

int main() {
    using namespace fg;
    PresentationMeter meter;
    int first{}, second{};
    PresentationGroup real{&first, ViewMode::mono};
    meter.track(&first);
    auto initial = meter.snapshot();
    meter.finish({}, true); // test or held virtual frame
    meter.finish({&second}, true);
    meter.resize(&second);
    assert(!meter.snapshot().base && meter.snapshot().epoch == initial.epoch);
    meter.finish(real, true);
    auto mono = meter.snapshot();
    assert(mono.base == 1 && mono.physical == 1 && !mono.generated && !mono.stereo);

    // A non-virtual camera setup physically repeats one pair while
    // rendering the next. The repeat is neither a real nor a generated frame.
    real.mode = ViewMode::cameras;
    meter.finish(real, true);
    real.pair = 10;
    meter.finish(real, true);
    meter.finish(real, true); // same pair ID is not a second base
    auto stereo = meter.snapshot();
    assert(stereo.epoch != mono.epoch && stereo.stereo && !stereo.direct);
    assert(stereo.base == 1 && stereo.physical == 3 && !stereo.generated);

    // Direct FG: a warmup frame, three successful interpolations, then a
    // partial group with one successful interpolation and a successful real.
    real.direct = true;
    real.pair = 11;
    meter.finish(real, true);
    auto warmup = meter.snapshot();
    assert(warmup.direct && warmup.epoch != stereo.epoch);
    assert(warmup.base == 1 && warmup.physical == 1 && warmup.generated == 0);
    real.generated = 3;
    real.pair = 12;
    auto pending = real;
    meter.finish({}, true); // queuing a deferred flip does not commit it
    assert(meter.snapshot().physical == 1);
    meter.finish(pending, true);
    real.generated = 1;
    real.pair = 13;
    meter.finish(real, true);
    auto direct = meter.snapshot();
    assert(direct.base == 3 && direct.generated == 4 && direct.physical == 7);

    // Real flip failed after an interpolation. Never derive a multiplier
    // across the failed delivery, even if it was deferred.
    meter.finish(real, false);
    auto failed = meter.snapshot();
    assert(failed.epoch != direct.epoch && !failed.base);
    assert(failed.physical == 1 && failed.generated == 1);
    meter.resize(&first);
    assert(meter.snapshot().epoch != failed.epoch && meter.snapshot().physical == 0);
    meter.track(&second);
    meter.finish(pending, true); // old swapchain arrived late
    assert(!meter.snapshot().physical);
    meter.finish({&second, ViewMode::mono, false, true}, true);
    auto native = meter.snapshot();
    assert(native.nativeGeneration && !native.direct && native.base == 1 && !native.generated);
    meter.finish({&second, ViewMode::depth}, true);
    auto depth = meter.snapshot();
    assert(!depth.nativeGeneration && depth.epoch != native.epoch && depth.base == 1);

    // Snapshotting on another thread must not split the real flip from
    // its generated presentations.
    meter.track(&first);
    std::thread writer([&] {
        for (unsigned i = 1; i <= 50000; ++i)
            meter.finish({&first, ViewMode::cameras, true, false, i, 3}, true);
    });
    for (;;) {
        const auto counts = meter.snapshot();
        assert(counts.generated == 3 * counts.base && counts.physical == 4 * counts.base);
        if (counts.base == 50000) break;
    }
    writer.join();
}
