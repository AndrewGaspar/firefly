#include "../src/fg_camera.h"
#include <cassert>

using fg::Camera;
int main() {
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
}
