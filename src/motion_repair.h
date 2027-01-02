#pragma once
#include "fg_camera.h"

namespace fg {
// b0 in motion_repair.hlsl. Matrices are row-major, using row vectors.
struct RepairConstants {
    uint32_t width, height;
    float depthA, depthB; // raw D3D depth = A + B / view Z
    float separation, convergence, jitterX, jitterY;
    float clipToPrevious[16];
};
static_assert(sizeof(RepairConstants) == 24 * 4);

inline bool repairConstants(RepairConstants& dst, const eyes::Frame& left,
                            const eyes::Frame& right, const Camera& a, const Camera& b,
                            unsigned width, unsigned height) {
    if (!width || !height || !left.stereo || !right.stereo || left.eye || right.eye != 1 ||
        !left.pair || left.pair != right.pair || left.number + 1 != right.number ||
        left.retired || right.retired || left.suppress || right.suppress || left.reset || right.reset ||
        left.separation != right.separation || left.convergence != right.convergence ||
        !(right.separation > 0 && right.separation <= .08f && right.convergence > 0) ||
        !std::isfinite(right.convergence)) return false;

    // These games supply unjittered current-to-previous UV offsets including
    // camera motion. Reject alternate encodings and discontinuities.
    for (const Camera* c : {&a, &b}) {
        if (c->reset == 1 || c->paused == 1 || c->ortho == 1 || c->motion != 1 ||
            c->dilated == 1 || c->jittered == 1 || c->is3D == 1 ||
            c->scale[0] != 1 || c->scale[1] != 1 ||
            !(std::abs(c->jitter[0]) <= 1 && std::abs(c->jitter[1]) <= 1)) return false;
    }
    const auto& p = b.matrices[0];
    if (p[11] != 1 || p[15] != 0 || p[14] == 0 ||
        !(std::abs(p[8] - right.separation) < 1.e-6f) ||
        !(std::abs(a.matrices[0][8] + left.separation) < 1.e-6f) ||
        a.jitter[0] != b.jitter[0] || a.jitter[1] != b.jitter[1]) return false;
    for (unsigned i = 0; i < 16; ++i) {
        if (!std::isfinite(p[i]) || !std::isfinite(b.matrices[3][i]) ||
            (i != 8 && p[i] != a.matrices[0][i])) return false;
    }
    dst = {width, height, p[10], p[14], right.separation, right.convergence,
           b.jitter[0], b.jitter[1], {}};
    std::memcpy(dst.clipToPrevious, b.matrices[3], sizeof dst.clipToPrevious);
    return true;
}
} // namespace fg
