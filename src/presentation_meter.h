#pragma once
#include "presentation_counts.h"
#include <mutex>

namespace fg {
enum class ViewMode { mono, depth, cameras };

// An eye that repeats the previous pair can still flip a physical image
// on a nonvirtual chain. Only fresh pairs carry a nonzero pair ID.
struct PresentationGroup {
    const void* chain{};
    ViewMode mode{};
    bool direct{}, nativeGeneration{};
    std::uint64_t pair{};
    unsigned generated{};
};

class PresentationMeter {
    std::mutex lock;
    const void* primary{};
    PresentationCounts counts{};
    ViewMode mode{};
    std::uint64_t lastPair{};

    void restart() {
        counts = {0, 0, 0, counts.epoch + 1};
        mode = ViewMode::mono;
        lastPair = 0;
    }

public:
    void track(const void* chain) {
        std::lock_guard guard(lock);
        primary = chain;
        restart();
    }
    void resize(const void* chain) {
        std::lock_guard guard(lock);
        if (chain == primary) restart();
    }
    PresentationCounts snapshot() {
        std::lock_guard guard(lock);
        return counts;
    }
    // A deferred Present is committed once, when the render thread collects
    // the worker's status. Never acquire this lock during a DXGI or SDK call.
    void finish(const PresentationGroup& group, bool success) {
        if (!group.chain) return; // test, untracked or held
        std::lock_guard guard(lock);
        if (group.chain != primary) return;
        if (!success || mode != group.mode || counts.direct != group.direct ||
            counts.nativeGeneration != group.nativeGeneration ||
            (group.pair && group.pair < lastPair)) restart();
        mode = group.mode;
        counts.stereo = mode == ViewMode::cameras;
        counts.direct = group.direct;
        counts.nativeGeneration = group.nativeGeneration;
        // An occluded/failed real flip breaks the sample. Its preceding
        // successful interpolation calls have no base in the new window.
        counts.generated += group.generated;
        counts.physical += group.generated;
        if (!success) return;
        ++counts.physical;
        if (counts.stereo) {
            if (!group.pair || group.pair == lastPair) return;
            lastPair = group.pair;
        }
        ++counts.base;
    }
};
}
