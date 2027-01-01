// Portable checks for the engines' row-vector lens transform.
#include "../src/eye_camera.h"
#include <cassert>
#include <initializer_list>

namespace {
using namespace eyes;

void rebuild(Camera *c, const Vec *reference) {
    // Identity pose looking down +Z, with subpixel jitter.
    if (reference)
        c->reference = *reference;
    c->projection[0] = -c->zoom;
    c->projection[5] = c->zoom / c->aspect;
    c->projection[8] = -c->lensTransform.z;
    c->projection[9] = c->lensTransform.w;
    c->projection[11] = 1;
    for (unsigned i = 0; i < 16; i++) {
        c->stableProjection[i] = c->projection[i];
        c->otherProjection[i] = (i == 8 || i == 9) ? 0.f : c->projection[i];
        c->worldToClipStable[i] = c->worldToClip[i] = c->projection[i];
        c->otherWorldToClip[i] = c->otherProjection[i];
    }
    c->worldToClip[12] = c->worldToClipStable[12] = c->otherWorldToClip[12] =
        -c->position.x * c->projection[0];
}
Camera fixture(float zoom = 1.3333334f) {
    Camera c{};
    c.axisX.x = c.up.y = c.axisZ.z = 1.f;
    c.aspect = 9.f / 16.f;
    c.zoom = zoom;
    c.nearZ = .24f;
    c.farZ = 5000.f;
    c.lensTransform = {1.f, 1.f, .000354f, -.000126f};
    rebuild(&c, nullptr);
    return c;
}

bool close(float a, float b) { return std::abs(a - b) < .000001f; }
void lensTest(float separation, float convergence, float zoom) {
    auto original = fixture(zoom);
    Camera pair[2] = {original, original};
    for (unsigned eye = 0; eye < 2; eye++) {
        const Frame f{123 + eye, 1, eye, true, false, false, separation, convergence};
        auto &c = pair[eye];
        auto m = lens(f, c.projection[0]);
        assert(offset(c, f, rebuild, m));
        assert(c.nearZ == original.nearZ && c.farZ == original.farZ);
        assert(c.position.y == 0 && c.position.z == 0);
        assert(c.reference.x == c.position.x);
        assert(close(c.projection[8], original.projection[8] + m.shift));
        assert(c.projection[9] == original.projection[9]);
        assert(close(c.otherProjection[8], m.shift));
        assert(close(c.stableProjection[8], original.projection[8] + m.shift));
        assert(close(c.lensTransform.z, original.lensTransform.z - m.shift));
        assert(!jumped(c, original));
    }
    // Full image-space disparity in units of a single eye width.
    for (float depth : {.5f, 1.f, convergence, 10.f, 5000.f}) {
        auto x = [&](const Camera &c) {
            return .5f * (c.worldToClip[8] + c.worldToClip[12] / depth);
        };
        assert(close(x(pair[0]) - x(pair[1]), separation * (convergence / depth - 1.f)));
    }
}
}
int main() {
    lensTest(.02f, 3, 1.3333334f);
    lensTest(.008f, 1.25f, 1.14028f);
    lensTest(0, 1.5f, 2.777778f);
    Frame f{};
    auto c = fixture(), changed = c;
    assert(!offset(c, f, rebuild, {}));
    f.stereo = true;
    assert(!offset(c, f, nullptr, {}));
    changed.axisZ.z = -1;
    assert(jumped(c, changed));
    changed = c;
    changed.position.x = 5;
    assert(jumped(c, changed));
    changed = c;
    changed.zoom *= 1.4f;
    assert(jumped(c, changed));
    changed = c;
    changed.nearZ = 0;
    assert(!offset(changed, f, rebuild, {}));
}
