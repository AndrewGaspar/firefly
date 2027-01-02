#pragma once
#include "eye_camera.h"

namespace eyes {
// Part I strips the entire lens on a private copy used after AA. Preserve
// the title's zero jitter and restore the off-axis lens. The native pass
// rebuilds its own view and projection matrices.
inline bool restoreWorldLens(Camera &copy, const Camera &eye, const Frame &f) {
    if (!f.stereo || !f.pair || f.retired || f.eye > 1 ||
        !(f.separation > 0 && f.separation <= .08f) || !valid(copy) || !valid(eye))
        return false;
    const auto &lens = copy.lensTransform, &jitter = copy.jitter;
    if (lens.x != 1 || lens.y != 1 || lens.z != 0 || lens.w != 0 ||
        jitter.x != 0 || jitter.y != 0 || (copy.rest[0x10] & 0x49))
        return false;
    auto matches = [](float a, float b) { return std::abs(a - b) < .00002f; };
    auto same = [&](const Vec &a, const Vec &b) {
        return matches(a.x, b.x) && matches(a.y, b.y) && matches(a.z, b.z);
    };
    const float shift = f.headX + (f.eye ? f.separation : -f.separation);
    if (!same(copy.position, eye.position) || !same(copy.axisX, eye.axisX) ||
        !same(copy.up, eye.up) || !same(copy.axisZ, eye.axisZ) ||
        !matches(copy.zoom, eye.zoom) || !matches(copy.aspect, eye.aspect) ||
        !(std::abs(eye.projection[8] - eye.jitter.x - shift) < .000002f) ||
        !(f.headScale >= .5f && f.headScale <= 1.5f) ||
        (f.headY && !(std::abs(eye.projection[9] - eye.jitter.y - f.headY) < .000002f)))
        return false;
    copy.lensTransform.x = copy.lensTransform.y = f.headScale;
    copy.lensTransform.z = -shift;
    copy.lensTransform.w = f.headY;
    return true;
}
} // namespace eyes
