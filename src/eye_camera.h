#pragma once
#include "eyes.h"
#include <cmath>
#include <cstddef>

namespace eyes {
// The tracker is sampled at the first main camera setter, before the
// renderer publishes either member of the pair. A second call for the
// same frame and the held render must reuse that exact observation.
struct PanelPair {
    Frame left{};

    template<class Observe> bool latch(Frame &f, Observe observe) {
        if (!f.stereo || !f.pair || f.eye > 1)
            return false;
        if (left.pair != f.pair) {
            if (f.eye || f.pair < left.pair)
                return false;
            const bool gap = !left.pair || left.number + 2 != f.number || left.pair + 1 != f.pair;
            const auto sample = observe(f.reset || gap);
            f.reset |= gap || sample.reset;
            if (std::abs(sample.x) <= .9f && std::abs(sample.y) <= .9f &&
                sample.scale >= .5f && sample.scale <= 1.5f) {
                f.headX = sample.x;
                f.headY = sample.y;
                f.headScale = sample.scale;
            } else {
                f.reset = true;
                f.headX = f.headY = 0;
                f.headScale = 1;
            }
            f.previousHeadScale = f.reset ? f.headScale : left.headScale;
            left = f;
        }
        if (f.number != left.number + f.eye)
            return false;
        f.headX = left.headX;
        f.headY = left.headY;
        f.headScale = left.headScale;
        f.previousHeadScale = left.previousHeadScale;
        f.reset |= left.reset;
        return true;
    }
};

// A mode change can occur while older cameras are still being recorded or
// queued for Present. Keep their render identities intact (including the
// eye used for DLSS history), but never reuse them in a later stereo session.
struct Sequence {
    uint64_t nextPair{}, retiredThrough{};
    Frame last{};
    void disable() {
        retiredThrough = nextPair;
        last = {};
    }
    Frame begin(uint64_t number, bool swap, float separation, float convergence) {
        if (last.stereo && last.number == number)
            return last;
        const bool adjacent = last.stereo && last.number + 1 == number;
        if (adjacent && !last.eye) {
            last.eye = 1;
            last.number = number;
        } else {
            const bool reset = !adjacent || last.separation != separation || last.convergence != convergence;
            last = {number, ++nextPair, 0, true, reset, swap, separation, convergence};
        }
        return last;
    }
    Frame present(Frame frame) const {
        frame.retired = frame.stereo && frame.pair <= retiredThrough;
        return frame;
    }
};

// Compare submitted input sizes using render identities, independently
// of the order in which the two command lists were recorded. A dynamic
// resolution controller can resize continuously. Only hide a transition
// after a stable interval, never a sustained run of valid game frames.
struct InputExtents {
    struct Sample {
        uint64_t pair{}, number{};
        unsigned width{}, height{};
        bool mixed{};
    };
    static constexpr unsigned count = 32;
    Sample slots[count]{};
    uint64_t lastMismatch{};
    void record(const Frame &f, unsigned width, unsigned height) {
        if (!f.stereo || !f.pair || !width || !height)
            return;
        const uint64_t left = f.number - f.eye;
        auto &l = slots[left % count], &r = slots[(left + 1) % count];
        slots[f.number % count] = {f.pair, f.number, width, height};
        if (l.pair != f.pair || r.pair != f.pair || l.number != left || r.number != left + 1 ||
            (l.width == r.width && l.height == r.height))
            return;
        r.mixed = !lastMismatch || f.pair > lastMismatch + 30;
        lastMismatch = f.pair;
    }
    bool suppress(const Frame &f) const {
        const auto &r = slots[f.number % count];
        return f.stereo && f.eye == 1 && r.pair == f.pair && r.number == f.number && r.mixed;
    }
    bool resetHistory(const Frame &f) const {
        const uint64_t priorRight = f.number - f.eye - 1;
        const auto &r = slots[priorRight % count];
        return f.stereo && r.pair + 1 == f.pair && r.number == priorRight && r.mixed;
    }
};
struct Vec {
    float x, y, z, w;
};
struct alignas(16) Camera {
    float viewToWorld[16], worldToView[16], projection[16];
    float worldToClip[16], worldToClipStable[16], stableProjection[16];
    float relativeToWorld[16], relativeToClip[16], relativeView[16];
    Vec reference;
    float otherProjection[16], otherWorldToClip[16], otherRelativeToClip[16];
    Vec axisX, up, axisZ, position;
    float aspect, zoom, nearZ, farZ;
    unsigned char internal[0x380 - 0x360];
    Vec lensTransform, jitter;
    unsigned char rest[0x3d0 - 0x3a0];
};
static_assert(sizeof(Camera) == 0x3d0 && offsetof(Camera, axisX) == 0x310 &&
              offsetof(Camera, projection) == 0x80 && offsetof(Camera, lensTransform) == 0x380 &&
              offsetof(Camera, jitter) == 0x390);
using Rebuild = void (*)(Camera *, const Vec *);

struct Lens {
    float distance; // translation in world units along the camera X axis
    float shift;    // signed clip-X adjustment, in units of clip W
};
inline Lens lens(const Frame &f, float p00) {
    // At depth z, x_ndc moves by shift - p00*distance/z. At convergence
    // the two terms cancel. One eye moves half the requested UV disparity.
    const float shift = f.eye ? f.separation : -f.separation;
    return {shift * f.convergence / p00, shift};
}
inline void shear(float (&m)[16], float dx, float dy) {
    for (unsigned i = 0; i < 16; i += 4) {
        m[i] += m[i + 3] * dx;
        m[i + 1] += m[i + 3] * dy;
    }
}
// The engine can rebuild the alternate projection from an identity lens.
// Correct all X/Y columns, retaining the native depth and W of this pass.
struct Frustum {
    float px, py, sx, sy;
    explicit Frustum(const float (&p)[16]) : px(p[0]), py(p[5]), sx(p[8]), sy(p[9]) {}
    Frustum(const float (&p)[16], float k, float x, float y)
        : px(p[0] * k), py(p[5] * k), sx(p[8] + x), sy(p[9] + y) {}

    template<class... Matrices>
    bool restore(float (&projection)[16], Matrices &...derived) const {
        if (projection[0] == px && projection[5] == py &&
            projection[8] == sx && projection[9] == sy)
            return true;
        if ((!projection[0] && px) || (!projection[5] && py))
            return false;
        const auto x = px == projection[0] ? 1.f : px / projection[0];
        const auto y = py == projection[5] ? 1.f : py / projection[5];
        const auto dx = sx - projection[8] * x, dy = sy - projection[9] * y;
        if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(dx) ||
            !std::isfinite(dy) || !(x > 0 && y > 0))
            return false;
        auto adjust = [&](float (&m)[16]) {
            if (x != 1 || y != 1) {
                for (unsigned i = 0; i < 16; i += 4) {
                    m[i] *= x;
                    m[i + 1] *= y;
                }
            }
            shear(m, dx, dy);
        };
        adjust(projection);
        (adjust(derived), ...);
        return true;
    }
};
inline bool panelLens(const Camera &c) {
    return c.projection[0] < -.001f && c.projection[5] > .001f &&
           std::isfinite(c.projection[5]) && !(c.rest[0x10] & 0x40) &&
           std::abs(c.projection[8] - c.jitter.x) < .000002f &&
           std::abs(c.projection[9] - c.jitter.y) < .000002f;
}
inline bool valid(const Camera &c) {
    const auto &x = c.axisX;
    return std::isfinite(c.position.x) && std::isfinite(c.position.y) && std::isfinite(c.position.z) &&
           std::abs(x.x * x.x + x.y * x.y + x.z * x.z - 1.f) < .001f &&
           std::abs(c.projection[0]) > .001f && std::isfinite(c.projection[0]) &&
           c.projection[11] == 1.f && c.projection[15] == 0.f && c.aspect > 0 && c.zoom > 0 &&
           c.nearZ > 0 && c.farZ > c.nearZ;
}
inline bool jumped(const Camera &a, const Camera &b) {
    auto dot = [](const Vec &v, const Vec &w) { return v.x * w.x + v.y * w.y + v.z * w.z; };
    auto x = a.position.x - b.position.x, y = a.position.y - b.position.y,
         z = a.position.z - b.position.z;
    return x * x + y * y + z * z > 1.f || dot(a.axisZ, b.axisZ) < .7f || dot(a.up, b.up) < .7f ||
           a.zoom > b.zoom * 1.25f || b.zoom > a.zoom * 1.25f;
}
inline float haltonX(uint64_t number) {
    float x = -.5f, digit = .5f;
    for (unsigned n = unsigned(number % 1024) + 1; n; n >>= 1, digit *= .5f)
        if (n & 1)
            x += digit;
    return x;
}
// Both eyes use the first render's sample. Taking every other Halton
// sample fixes the leading base-two digit, covering only half a pixel
// horizontally. Drop that digit. The base-three vertical phase already
// covers the full pixel. Only touch a recognised jittered pinhole lens.
inline void pairJitter(Camera &c, const Camera *prior, uint64_t number) {
    auto &j = c.jitter;
    if ((j.x == 0 && j.y == 0) ||
        !(std::abs(j.x) < .01f && std::abs(j.y) < .01f &&
          std::abs(j.x - c.projection[8]) < 1.e-7f &&
          std::abs(j.y - c.projection[9]) < 1.e-7f &&
          std::abs(c.lensTransform.z + j.x) < 1.e-7f))
        return;
    const float x = haltonX(number);
    if (x != 0.f) {
        // The engine stores jitter as NDC. Recover 2/renderWidth from
        // this frame so a live render scale change has no stale divisor.
        const float step = j.x / x;
        if (step > 0.f && step < .02f &&
            std::abs(j.z - haltonX(number - 1) * step) < 1.e-7f) {
            const float delta = (x - std::copysign(.5f, x)) * step;
            c.lensTransform.z -= delta;
            c.projection[8] += delta;
            c.stableProjection[8] += delta;
            j.x += delta;
        }
    }
    // Native motion compensation subtracts the remembered previous
    // sample. It must describe the same camera as the previous matrices.
    j.z = prior ? prior->jitter.x : j.x;
    j.w = prior ? prior->jitter.y : j.y;
}
inline bool offset(Camera &c, const Frame &f, Rebuild rebuild, Lens move, Vec *midpoint = nullptr) {
    if (!f.stereo || !valid(c) || !rebuild)
        return false;
    if (!std::isfinite(move.distance) || !std::isfinite(move.shift))
        return false;
    const auto k = f.headScale, sx = move.shift + f.headX, sy = f.headY;
    const Frustum primary(c.projection, k, sx, sy);
    const Frustum stable(c.stableProjection, k, sx, sy);
    const Frustum other(c.otherProjection, k, sx, sy);
    if (f.headX || f.headY || k != 1) {
        if (!panelLens(c) || !(k >= .5f && k <= 1.5f) ||
            !(std::abs(f.headX) <= .9f && std::abs(f.headY) <= .9f))
            return false;
        // At the glass plane, perspective scale cancels the axial motion.
        // Horizontal and vertical displacement cancel the two clip offsets.
        const float x = f.headX * f.convergence / c.projection[0];
        const float y = f.headY * f.convergence / c.projection[5];
        const float z = (1 - k) * f.convergence;
        c.position.x += x * c.axisX.x + y * c.up.x + z * c.axisZ.x;
        c.position.y += x * c.axisX.y + y * c.up.y + z * c.axisZ.y;
        c.position.z += x * c.axisX.z + y * c.up.z + z * c.axisZ.z;
        c.lensTransform.x *= k;
        c.lensTransform.y *= k;
        c.lensTransform.w += sy;
    }
    if (midpoint)
        *midpoint = c.position;
    // The engine uses a separate vec4 for per-view projection scale and
    // shift. Both its finite and infinite-far projections negate offset X.
    c.lensTransform.z -= sx;
    c.position.x += move.distance * c.axisX.x;
    c.position.y += move.distance * c.axisX.y;
    c.position.z += move.distance * c.axisX.z;
    // A null reference would select the previously published global camera
    // (the opposite eye). The prepared main view uses its own origin.
    const auto reference = c.position;
    rebuild(&c, &reference);
    if (!valid(c))
        return false;
    // The native rebuild can pick a new temporal sample on the second
    // iteration. Retain the first eye's jitter in the jittered matrices.
    return primary.restore(c.projection, c.worldToClip, c.relativeToClip) &&
           stable.restore(c.stableProjection, c.worldToClipStable) &&
           other.restore(c.otherProjection, c.otherWorldToClip, c.otherRelativeToClip);
}
} // namespace eyes
