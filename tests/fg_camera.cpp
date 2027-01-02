#include "../src/fg_camera.h"
#include <cassert>

using fg::Camera;
void fieldsOfView() {
    eyes::Frame f{71, 35, 0, true, false, false, .006f, 3.f};
    float p[16]{};
    p[11] = 1;
    p[8] = -.31f;
    p[9] = .23f;
    f.headX = p[8] + f.separation;
    f.headY = p[9];
    for (float k : {.5f, 11.f / 12.f, 13.f / 12.f, 1.5f}) {
        f.headScale = k;
        p[0] = -1.1402815f * k;
        p[5] = -p[0] * 16 / 9;
        for (unsigned axis : {0u, 5u}) {
            const auto before = 2 * std::atan(k / std::abs(p[axis]));
            const auto current = 2 * std::atan(1.f / std::abs(p[axis]));
            auto fixed = fg::trackedFov(before, p, f);
            assert(fixed && std::abs(*fixed - current) < 1.e-6f);
            assert(!fg::trackedFov(*fixed, p, f));
            f.stereo = false;
            assert(!fg::trackedFov(before, p, f));
            f.stereo = true;
        }
        for (float unrelated : {0.f, .141f, 2.93f, INFINITY, NAN})
            assert(!fg::trackedFov(unrelated, p, f));
    }
    // The scalar remains at the horizontal base angle as focal length
    // changes. Use the actual matrix, including at the two axial limits.
    for (auto [scale, x, expected] : {std::array{.916667f, -1.04526f, 1.526545f},
                                      std::array{1.08333f, -1.2353f, 1.36104f}}) {
        p[0] = x;
        p[5] = -x * 16 / 9;
        f.headScale = scale;
        const auto fixed = fg::trackedFov(1.4399f, p, f);
        assert(fixed && std::abs(*fixed - expected) < 1.e-5f);
        p[15] = 1;
        assert(!fg::trackedFov(1.4399f, p, f));
        p[15] = 0;
        f.headScale = 1;
        assert(!fg::trackedFov(1.4399f, p, f));
    }
}

int main() {
    fieldsOfView();
    Camera c{};
    for (auto& m : c.matrices) {
        for (unsigned i = 0; i < 16; ++i) m[i] = i % 5 == 0 ? 1.f : 0.f;
    }
    c.matrices[0][8] = -.006f;
    c.matrices[1][8] = .006f;
    c.matrices[3][12] = .125f;
    c.matrices[4][12] = -.125f;
    for (float& value : c.matrices[2]) value = std::numeric_limits<float>::max();
    c.pinhole[1] = std::numeric_limits<float>::max();
    c.scale[0] = c.scale[1] = 1;
    c.motion = c.paused = c.dilated = c.jittered = 1;
    auto decoded = fg::decodeCamera(&c, false);
    assert(decoded.paused && !decoded.ortho && decoded.dilated && decoded.jittered);
    assert(decoded.pinhole[1] == 0 && decoded.matrices[2][0] == 1 && decoded.matrices[2][5] == 1);
    assert(decoded.matrices[2][1] == 0 && decoded.matrices[2][15] == 1);
    auto sl2 = fg::decodeCamera(&c, true);
    assert(!sl2.paused && sl2.ortho && !sl2.dilated && sl2.jittered);
    assert(sl2.motion && !sl2.reset);
    c.matrices[2][0] = .9875f;
    assert(fg::decodeCamera(&c, false).matrices[2][0] == c.matrices[2][0]);

    eyes::Frame left{71, 35, 0, true, false, false, .006f, 3.f};
    auto right = left;
    right.number++;
    right.eye = 1;
    fg::ViewHistory views;
    Camera result{};
    assert(!views.take(0, left, result));
    views.record(&decoded, 0, false, left);
    decoded.matrices[0][8] = .006f;
    decoded.matrices[1][8] = -.006f;
    decoded.basis[0][0] = 3.f;
    views.record(&decoded, 0, false, right);
    auto wrong = left;
    wrong.pair++;
    assert(!views.take(0, wrong, result));
    wrong = left;
    wrong.eye = 1;
    assert(!views.take(0, wrong, result));
    assert(!views.take(1, left, result));
    assert(views.take(0, right, result));
    assert(result.basis[0][0] == 3.f);
    assert(!fg::cameraMetrics(result, right).shift);
    assert(!views.take(0, right, result));
    assert(views.take(0, left, result));
    assert(!result.basis[0][0]);
    auto metric = fg::cameraMetrics(result, left);
    assert(!metric.inverse && !metric.motion && !metric.shift);
    assert(fg::cameraMetrics(result, right).shift > .01f);
    result.matrices[4][12] += 1.f;
    assert(fg::cameraMetrics(result, left).motion > .9f);

    views.record(&decoded, 0, false, right);
    auto future = right;
    future.number += 32;
    future.pair += 16;
    future.reset = true;
    views.record(&decoded, 0, false, future);
    assert(!views.take(0, right, result));
    assert(views.take(0, future, result) && result.reset);
    views.record(&decoded, 0, false, left);
    views.clear();
    assert(!views.take(0, left, result));

    // Both eyes can have negative horizontal shifts. Keep a view only
    // for the exact tracker sample used to construct its projection.
    right.headX = -.18f;
    right.headY = .125f;
    right.headScale = 1.05f;
    right.previousHeadScale = 1.04f;
    decoded.matrices[0][8] = right.headX + right.separation;
    decoded.matrices[0][9] = right.headY;
    for (bool modern : {false, true}) {
        views.record(&decoded, 0, modern, right);
        for (auto field : {&eyes::Frame::headX, &eyes::Frame::headY, &eyes::Frame::headScale,
                           &eyes::Frame::previousHeadScale}) {
            auto stale = right;
            stale.*field += .01f;
            assert(!views.take(0, stale, result));
        }
        assert(views.take(0, right, result));
        assert(!result.reset && !fg::cameraMetrics(result, right).shift);
        result.matrices[0][9] = 0;
        assert(fg::cameraMetrics(result, right).shift == .125f);
    }
}
