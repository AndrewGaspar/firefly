#pragma once
#include "eyes.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <cstddef>
#include <cstring>

namespace fg {
// Streamline 1 camera payload, also the owned representation for SL 2.
// None of these values can point into the caller's transient constants.
struct Camera {
    float matrices[5][16], jitter[2], scale[2], pinhole[2], basis[4][3];
    float nearZ, farZ, fov, aspect, invalid;
    unsigned char inverted, motion, is3D, reset, paused, ortho, dilated, jittered;
};
static_assert(offsetof(Camera, inverted) == 412 && offsetof(Camera, paused) == 416 &&
              sizeof(Camera) == 420);

inline Camera decodeCamera(const void* constants, bool modern) {
    Camera view{};
    if (!modern) {
        std::memcpy(&view, constants, sizeof(view));
    } else {
        // SL 2 omits paused. Its last three flags move one byte earlier.
        constexpr auto prefix = offsetof(Camera, paused);
        const auto* bytes = static_cast<const unsigned char*>(constants);
        std::memcpy(&view, bytes, prefix);
        view.ortho = bytes[prefix];
        view.dilated = bytes[prefix + 1];
        view.jittered = bytes[prefix + 2];
    }
    // Direct NGX bypasses Streamline's handling of optional fields. Neither
    // game needs a lens distortion transform for the stereo frustum shift.
    // Preserve custom matrices. Replace only empty or unset parameters.
    constexpr float unset = std::numeric_limits<float>::max();
    auto& lens = view.matrices[2];
    bool empty = true;
    for (float v : lens) empty &= v == 0.f || v == unset;
    if (empty) {
        for (unsigned i = 0; i < 16; ++i)
            lens[i] = i % 5 == 0 ? 1.f : 0.f;
    }
    for (float& v : view.pinhole)
        if (v == unset) v = 0.f;
    return view;
}

struct CameraMetrics {
    float inverse, motion, shift;
};

// Check near-identity of forward/inverse pairs in double precision.
// A numerical residual is more useful than exact equality with large
// camera translations. Do not treat a reset as zero world motion.
inline float inverseError(const float (&a)[16], const float (&b)[16]) {
    double error = 0;
    for (unsigned i = 0; i < 4; ++i) {
        for (unsigned j = 0; j < 4; ++j) {
            double entry = i == j ? -1.0 : 0.0;
            for (unsigned k = 0; k < 4; ++k)
                entry += double(a[i * 4 + k]) * b[k * 4 + j];
            if (!std::isfinite(entry)) return std::numeric_limits<float>::infinity();
            error = std::max(error, std::abs(entry));
        }
    }
    return static_cast<float>(error);
}

inline CameraMetrics cameraMetrics(const Camera& view, const eyes::Frame& frame) {
    const auto& m = view.matrices;
    const float expected = frame.eye ? frame.separation : -frame.separation;
    return {inverseError(m[0], m[1]), inverseError(m[3], m[4]),
            frame.stereo ? std::abs(m[0][8] - expected) : 0.f};
}

// Protected by the guide collection mutex. Streamline can submit the next
// camera while the previous eye's guides are still being recorded.
class ViewHistory {
    struct Entry {
        Camera camera{};
        eyes::Frame frame{};
        unsigned viewport{};
        bool ready{};
    };
    std::array<Entry, 32> entries{};
public:
    void record(const void* constants, unsigned viewport, bool modern, const eyes::Frame& frame) {
        auto& slot = entries[frame.number % entries.size()];
        if (!constants) {
            slot.ready = false;
            return;
        }
        slot = {decodeCamera(constants, modern), frame, viewport, true};
    }
    bool take(unsigned viewport, const eyes::Frame& frame, Camera& view) {
        auto& slot = entries[frame.number % entries.size()];
        const auto& recorded = slot.frame;
        if (!slot.ready || slot.viewport != viewport || recorded.number != frame.number ||
            recorded.stereo != frame.stereo || recorded.pair != frame.pair ||
            recorded.eye != frame.eye || (frame.stereo && (!frame.pair || frame.eye > 1)))
            return false;
        slot.ready = false;
        view = slot.camera;
        if (frame.reset) view.reset = 1;
        return true;
    }
    void clear() {
        for (auto& slot : entries) slot.ready = false;
    }
};
} // namespace fg
