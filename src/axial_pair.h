#pragma once
#include "fg_camera.h"

namespace dlss::motion {
inline bool matchingEyes(const eyes::Frame& a, const eyes::Frame& b) {
    return a.stereo && b.stereo && !a.reset && !b.reset && !a.retired && !b.retired && !a.suppress &&
           !b.suppress && a.eye <= 1 && a.eye == b.eye && a.swap == b.swap && a.pair && b.pair &&
           a.separation == b.separation && a.convergence == b.convergence;
}

inline bool sameView(const eyes::Frame& a, const eyes::Frame& b) {
    return matchingEyes(a, b) && a.pair == b.pair && a.number == b.number && fg::sameHead(a, b);
}

inline bool consecutive(const eyes::Frame& a, const eyes::Frame& b) {
    return matchingEyes(a, b) && a.pair + 1 == b.pair && a.number + 2 == b.number &&
           a.headScale == b.previousHeadScale;
}

// A historical read pins the prior slot until the current right completes.
// With three pairs in the ring, only the following two submissions precede
// that slot's next reuse. Prefer ordinary repair if the GPU is further back.
// This estimate never substitutes for the actual slot retirement fence.
inline bool historyHeadroom(uint64_t signal, uint64_t done) {
    return done != UINT64_MAX && done <= signal && signal - done <= 2;
}

// The renderer may recycle a slot after *both* its own submission and
// the most recent successful borrower. Pin while either list is unsubmitted.
struct Lease {
    uint64_t pending{}, fence{}, epoch{}, borrower{}, acceptedAt{};
    unsigned accepted{};
    bool left{};

    bool idle(uint64_t done) const { return !pending && !borrower && done != UINT64_MAX && fence <= done; }
    bool accept(uint64_t token, uint64_t listToken, uint64_t currentEpoch, const eyes::Frame& captured,
                const eyes::Frame& evaluation, uint64_t now) {
        if (!token || pending != token || listToken != token || epoch != currentEpoch ||
            left != (evaluation.eye == 0) || !sameView(captured, evaluation))
            return false;
        const unsigned bit = 1u << evaluation.eye;
        if (accepted & bit) return false;
        accepted |= bit;
        if (evaluation.eye) acceptedAt = now;
        return true;
    }

    void submitted(uint64_t id, uint64_t value) {
        if (!id) return;
        if (pending == id) {
            pending = 0;
            fence = value;
        }
        if (borrower == id) {
            borrower = 0;
            fence = value;
        }
    }
    bool usable(uint64_t epochNow, uint64_t now) const {
        return epoch == epochNow && !left && !pending && !borrower && fence && accepted == 3 && acceptedAt &&
               now - acceptedAt <= 80;
    }
};

// A change of near plane or a large zoom step can invalidate the
// depth relationship even if the game did not set its reset flag.
inline bool stableLens(const fg::Camera& a, const fg::Camera& b, float priorScale = 1.f, float scale = 1.f) {
    const auto& p = a.matrices[0];
    const auto& q = b.matrices[0];
    // Compare the engine's zoom after removing known tracked magnification.
    if (!(priorScale > 0 && scale > 0)) return false;
    const float ratio = priorScale / scale;
    return a.inverted == b.inverted && p[14] != 0 && std::abs(p[10] - q[10]) <= .001f &&
           std::abs(q[14] / p[14] - 1.f) <= .01f && p[0] != 0 && p[5] != 0 &&
           std::abs(q[0] / p[0] * ratio - 1.f) <= .08f && std::abs(q[5] / p[5] * ratio - 1.f) <= .08f;
}
} // namespace dlss::motion
