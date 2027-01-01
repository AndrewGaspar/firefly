#include "window.h"
#include <cassert>
#include <cstdio>
#include <limits>
#include <string_view>

#ifdef NDEBUG
#error Build this offline checker with assertions enabled
#endif

namespace {
using namespace window_view;
eyes::Camera fixture(float zoom) {
    eyes::Camera c{};
    c.axisX.x = c.up.y = c.axisZ.z = 1;
    c.aspect = 9.f / 16;
    c.zoom = zoom;
    c.nearZ = .24f;
    c.farZ = 5000;
    c.projection[0] = -zoom;
    c.projection[5] = zoom / c.aspect;
    c.projection[8] = .00031f;
    c.projection[9] = -.00022f;
    c.projection[11] = 1;
    return c;
}
eyes::Frame frame(unsigned id, unsigned eye = 0) {
    return {2 * id + eye, id, eye, true, false, false, .006f, 3.f};
}
Sample input(unsigned n, float x = .06f, float y = .025f, float z = .66f, float ipd = .064f) {
    return {2 * n, true, {x - ipd / 2, y, z}, {x + ipd / 2, y, z}};
}
bool close(float a, float b) {
    return std::abs(a - b) < .000002f;
}

void geometry(const eyes::Camera &c) {
    const float px = c.projection[0], py = c.projection[5];
    Panel p;
    Tracker t;
    assert(!t.begin(frame(1, 1), c, p, nullptr, 0));
    auto initial = input(1);
    auto centred = t.begin(frame(1), c, p, &initial, 0).value();
    assert(centred.viewer.status == Status::centred);
    for (unsigned i = 0; i < 2; ++i) {
        auto v = centred.eye[i];
        auto old = eyes::lens(frame(1, i), px);
        assert(v.translation.x == old.distance && v.translation.y == 0 && v.translation.z == 0);
        assert(v.shiftX == old.shift && v.shiftY == 0 && v.scale == 1);
    }
    auto a = input(2), b = input(3);
    t.begin(frame(2), c, p, &a, .02);
    auto lean = t.begin(frame(3), c, p, &b, .45).value();
    assert(lean.viewer.status == Status::tracked);
    assert(close(lean.viewer.movement.x, .015f));
    assert(lean.eye[0].translation.x < 0 && lean.eye[0].translation.y > 0 &&
           lean.eye[0].translation.z < 0);
    assert(close(lean.eye[0].scale, 1.025f));
    auto unrelated = input(4, -.2f, -.05f, .45f);
    auto frozen = t.begin(frame(3, 1), c, p, &unrelated, .46, true).value();
    assert(frozen.eye[1].shiftX == lean.eye[1].shiftX);
    assert(frozen.eye[1].scale == lean.eye[1].scale);
    auto wrong = frame(3, 1);
    wrong.number++;
    assert(!t.begin(wrong, c, p, &a, .47));
    // A 5 mm reported IPD keeps its midpoint and the configured baseline.
    auto tight = input(5, .06f, .025f, .66f, .005f);
    auto stable = t.begin(frame(4), c, p, &tight, .49).value();
    assert(close(stable.eye[1].shiftX, lean.eye[1].shiftX));
    // Jitter is added separately, once. All points on the original glass
    // project exactly as before. Above and below it, use parallel axes.
    const auto f = frame(1);
    for (float z : {.5f, 1.5f, 3.f, 5.f, 80.f}) {
        float x[2], y[2];
        for (unsigned i = 0; i < 2; ++i) {
            const auto &v = lean.eye[i];
            const float depth = z - v.translation.z;
            x[i] = v.scale * px * (.31f - v.translation.x) / depth + v.shiftX + c.projection[8];
            y[i] = v.scale * py * (.21f - v.translation.y) / depth + v.shiftY + c.projection[9];
            if (z == f.convergence) {
                assert(close(x[i], px * .31f / z + c.projection[8]));
                assert(close(y[i], py * .21f / z + c.projection[9]));
            }
        }
        const auto &v = lean.eye[0];
        assert(close(y[0], y[1]));
        assert(close((x[0] - x[1]) / 2, f.separation * (v.convergence / (z - v.translation.z) - 1)));
    }
    auto moving = input(6);
    auto half = t.begin(frame(5), c, p, &moving, .64, true).value();
    moving.sequence += 2;
    auto hold = t.begin(frame(6), c, p, &moving, .80, true).value();
    assert(close(half.viewer.movement.x, .0075f));
    assert(hold.viewer.movement.x == 0 && hold.viewer.movement.y == 0);
    assert(hold.eye[0].scale == lean.eye[0].scale);
    auto cut = frame(7);
    cut.reset = true;
    assert(t.begin(cut, c, p, &moving, .82)->viewer.reset);
    assert(t.begin(frame(9), c, p, &moving, .84)->viewer.reset);
    assert(!t.begin(frame(8), c, p, &moving, .86));
    assert(!t.begin(frame(10), fixture(px), p, &moving, .9));
    assert(!t.begin(frame(10), c, Panel{0}, &moving, .9));
    assert(c.position.x == 0 && c.position.y == 0 && c.position.z == 0);
}

void tracking(const eyes::Camera &c, bool trace) {
    Tracker t;
    Panel p;
    unsigned id = 0;
    auto tick = [&](double now, const Sample *s, Seat seat = Seat::none) {
        auto q = t.begin(frame(++id), c, p, s, now, false, seat).value();
        if (trace) {
            const char *name = q.viewer.status == Status::tracked ? "tracking"
                               : q.viewer.status == Status::held  ? "held"
                                                                  : "centred";
            std::printf("%llu,%.3f,%s,%.6f,%.6f,%.6f,%.6f,%d\n", static_cast<unsigned long long>(q.id),
                        now, name, q.eye[0].shiftX, q.eye[1].shiftX, q.eye[0].shiftY, q.eye[0].scale,
                        int(q.viewer.reset));
        }
        return q.viewer;
    };
    auto a = input(1);
    assert(tick(0, &a).status == Status::centred);
    assert(tick(.001, &a).movement.x == 0);
    a.sequence += 2;
    tick(.002, &a);
    a.sequence += 2;
    auto held = tick(.41, &a);
    assert(close(held.movement.x, .015f));
    a.tracked = false;
    a.sequence += 2;
    assert(tick(.5, &a).status == Status::held);
    a.sequence += 2;
    assert(tick(4, &a).movement.x == held.movement.x); // live writer, lost viewer
    a.tracked = true;
    a.sequence += 2;
    tick(4.1, &a);
    assert(tick(4.7, &a).status == Status::held); // stale sequence
    tick(7.2, nullptr);
    assert(tick(7.7, nullptr).movement.x == 0);
    auto b = input(10, .10f, .02f, .72f);
    tick(8, &b, Seat::measure);
    Viewer out{};
    for (unsigned i = 1; i <= 33; ++i) {
        b.sequence += 2;
        out = tick(8 + i / 30., &b);
    }
    assert(!out.measuring && close(out.seat.x, .1f) && close(out.seat.z, .72f));
    assert(close(out.movement.x, 0) && close(out.movement.z, 0));
    auto cleared = tick(9.2, &b, Seat::clear);
    assert(cleared.seat.x == 0 && cleared.reset);
    tick(9.3, nullptr, Seat::measure);
    assert(tick(14.4, nullptr).timedOut);
    assert(tick(14.9, nullptr).movement.x == 0);
    assert(!midpoint(input(1, 0, 0, .6f, 0)));
    b.sequence |= 1;
    assert(!midpoint(b));
    b.sequence++;
    b.left.z = std::numeric_limits<float>::quiet_NaN();
    assert(!midpoint(b));
    assert(close(bounded(-1, .04f), -.04f) && bounded(.1f, 0) == 0);
}
} // namespace

int main(int argc, char **argv) {
    bool trace = argc == 2 && std::string_view(argv[1]) == "--trace";
    if (trace)
        std::puts("pair,time,status,leftX,rightX,commonY,scale,reset");
    // Representative camera scales from Hometown, its cut and Patrol.
    for (float zoom : {1.94444f, 2.77778f, 1.3514225f})
        geometry(fixture(zoom));
    tracking(fixture(1.94444f), trace);
    if (!trace)
        std::puts("Synthetic head tracking checks passed");
}
