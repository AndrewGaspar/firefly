#include "../src/motion_pose.h"
#include <cassert>

using namespace fg;

Camera camera(bool right, float angle = 0) {
    Camera c{};
    auto& p = c.matrices[0];
    p[0] = -1.5f;
    p[5] = 2.f;
    p[8] = right ? .006f : -.006f;
    p[11] = 1.f;
    p[14] = .24f;
    for (int i = 0; i < 16; i += 5)
        c.matrices[3][i] = 1.f;
    const float x = std::cos(angle), s = std::sin(angle);
    c.basis[0][0] = -55.f + x * p[8] * 3 / p[0];
    c.basis[0][1] = 14.f;
    c.basis[0][2] = 336.f - s * p[8] * 3 / p[0];
    c.basis[1][1] = 1.f;
    c.basis[2][0] = x;
    c.basis[2][2] = -s;
    c.basis[3][0] = s;
    c.basis[3][2] = x;
    return c;
}
void offAxisPose() {
    // Translation plus a moving optical centre and focal length. Both
    // current eyes look left of centre and both prior eyes look right.
    auto tracked = [](bool right, float x, float y, float scale) {
        auto c = camera(right);
        auto& p = c.matrices[0];
        c.basis[0][0] += 3.f * x / p[0];
        c.basis[0][1] += 3.f * y / p[5];
        c.basis[0][2] += 3.f * (1 - scale);
        p[0] *= scale;
        p[5] *= scale;
        p[8] += x;
        p[9] += y;
        return c;
    };
    auto l = tracked(false, -.035f, .044f, 1.02f), r = tracked(true, -.035f, .044f, 1.02f);
    auto b = tracked(false, .02f, -.01f, .99f), a = tracked(true, .02f, -.01f, .99f);
    const auto& p = r.matrices[0];
    const auto& q = a.matrices[0];
    const float dx = r.basis[0][0] - a.basis[0][0];
    const float dy = r.basis[0][1] - a.basis[0][1];
    const float dz = r.basis[0][2] - a.basis[0][2];
    float m[16]{};
    assert(!pose::stable(m, l, r, b, a, 3840, 2160)); // identity would discard head movement
    auto& sl = r.matrices[3];
    sl[0] = q[0] / p[0];
    sl[5] = q[5] / p[5];
    sl[8] = (dx * q[0] + dz * q[8]) / p[14];
    sl[9] = (dy * q[5] + dz * q[9]) / p[14];
    sl[11] = dz / p[14];
    sl[12] = q[8] - sl[0] * p[8];
    sl[13] = q[9] - sl[5] * p[9];
    assert(pose::stable(m, l, r, b, a, 3840, 2160));
    for (double z : {.45, 3., 90.}) {
        const double x = -.12 * z, y = .076 * z;
        auto clip = [&](int j) {
            return m[j] * (x / z * p[0] + p[8]) + m[j + 4] * (y / z * p[5] + p[9]) +
                   m[j + 8] * p[14] / z + m[j + 12];
        };
        assert(std::abs(clip(0) / clip(3) - ((x + dx) / (z + dz) * q[0] + q[8])) < 1.e-6);
        assert(std::abs(clip(1) / clip(3) - ((y + dy) / (z + dz) * q[5] + q[9])) < 1.e-6);
        assert(std::abs(clip(3) - (z + dz) / z) < 1.e-6);
    }
}
int main() {
    offAxisPose();
    auto l = camera(false), r = camera(true);
    auto b = l, a = r;
    float m[16]{};
    auto project = [&] { return pose::stable(m, l, r, b, a, 2560, 1440); };
    assert(project());
    for (int i = 0; i < 16; i++)
        assert(std::abs(m[i] - float(i % 5 == 0)) < 1e-6);
    // A .17px discrepancy in supplied motion at rest should be corrected.
    r.matrices[3][12] = .17f / 1280;
    assert(project() && std::abs(m[12]) < 1e-7);
    // Larger changes to the supplied transform indicate different conventions.
    r.matrices[3][12] = .51f / 1280;
    assert(!project());
    r = camera(true);
    l = camera(false);
    // A motion of 1/32768 at z=336 is one ULP in world space.
    r.basis[0][2] += 1.f / 32768;
    l.basis[0][2] += 1.f / 32768;
    assert(project());
    assert(std::abs(m[11] * .24 - 1. / 32768) < 1e-10);
    assert(std::abs(m[8] * .24 - .006 / 32768) < 1e-10);
    r = camera(true, .00005f);
    l = camera(false, .00005f);
    assert(project() && m[12] < 0 && m[3] > 0);
    // Streamline may report the visual right direction while the projection
    // uses an engine X axis pointing left. The actual eye baseline resolves
    // the sign independently for both views before projecting the ray.
    const float expected = m[12];
    for (auto c : {&l, &r, &b, &a})
        for (float& x : c->basis[2])
            x = -x;
    assert(project() && m[12] == expected);
    for (auto c : {&l, &r, &b, &a})
        for (float& x : c->basis[2])
            x = -x;
    // Invalidation when a camera cut, uninitialized frame or a corrupted
    // pose slips past caller checks. Reset leaves zero constants untouched.
    float rejected[16]{};
    auto check = [&](const Camera& bad) {
        assert(!pose::stable(rejected, l, bad, b, a, 2560, 1440));
        for (float f : rejected)
            assert(f == 0);
    };
    auto bad = r;
    bad.reset = 1;
    check(bad);
    bad = r;
    bad.basis[2][0] = 0;
    check(bad);
    bad = r;
    bad.basis[3][0] = NAN;
    check(bad);
    bad = r;
    bad.basis[1][1] = INFINITY;
    check(bad);
    bad = r;
    bad.basis[0][2] = NAN;
    check(bad);
    bad = r;
    bad.matrices[3][3] = NAN;
    check(bad);
    bad = r;
    bad.matrices[0][0] = 0;
    check(bad);
    bad = r;
    bad.basis[0][2] += 1;
    check(bad);
    check(l);
    // A degenerate right view must fail even when both eye axes agree.
    auto dr = r, dl = l;
    dr.basis[1][1] = dl.basis[1][1] = 0;
    assert(!pose::stable(rejected, dl, dr, b, a, 2560, 1440));
    dl = l;
    dl.basis[1][1] = NAN;
    assert(!pose::stable(rejected, dl, r, b, a, 2560, 1440));
    auto old = a;
    old.basis[3][0] = NAN;
    assert(!pose::stable(rejected, l, r, b, old, 2560, 1440));
    old = a;
    old.basis[1][1] = 0;
    assert(!pose::stable(rejected, l, r, b, old, 2560, 1440));
    assert(!pose::stable(rejected, l, r, b, a, 0, 1440));
}
