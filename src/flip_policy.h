#pragma once
#include "eyes.h"

namespace flip {
// Presentation order can change independently of game frame order. A switch
// from camera stereo to mono may still have old eye frames in the queue.
struct Policy {
    bool virtualRequired;
    bool virtualReady;
    bool stereoRequested;
    bool camerasActive;

    constexpr bool completed(const eyes::Frame& frame, bool paired, bool held) const {
        return stereoRequested && camerasActive && frame.stereo && frame.eye == 1 &&
               frame.pair != 0 && !frame.retired && !frame.suppress && paired && !held;
    }

    constexpr bool allowGeneration(const eyes::Frame& frame, bool freshPair) const {
        if (frame.retired || frame.suppress) return false;
        if (stereoRequested) return freshPair && virtualReady;
        return !frame.stereo && (!virtualRequired || virtualReady);
    }
};

// A physical flip for a generated image must never advance this index.
// The caller runs this only after one successful logical Present.
constexpr unsigned next(unsigned current, unsigned count) {
    return current + 1 == count ? 0 : current + 1;
}
}
