#include "../src/head_tracker.h"
#include <cassert>
#include <limits>

using namespace head;
namespace {
constexpr Panel setup{.597f, .6f, 1, .2f, true, {}};
constexpr float aspect = 16.f / 9;
bool near(float a, float b) { return std::abs(a - b) < .00001f; }
Sample input(unsigned n, bool tracked = true) { return {n * 2, tracked, {.06f, .025f, .66f}}; }

void pages() {
    assert(userRuntime("Name:\tgame\nUid:\t100\t1000\t101\t102\nGid:\t10\n") == "/run/user/1000");
    assert(userRuntime("Uid: 1  2 \t3 4 \n") == "/run/user/2");
    for (auto prefix :
         {"", "Gid: 1 2 3 4\n", "Name: Uid: 1 2 3 4\n", "Uid: 1 2 3 4", "Uid: 1 2 3\n", "Uid: 1 2 3 4 5\n",
          "Uid: 1 2/other 3 4\n", "Uid: 1 -2 3 4\n", "Uid: 1 4294967295 3 4\n", "Uid: 1 42949672960 3 4\n"})
        assert(userRuntime(prefix).empty());
    assert(pagePath(false, false, "", "/run/user/1000") == "/run/user/1000/hypxr-eyes");
    for (auto dir : {"", "/", "relative", "/tmp/../test", "//server", "/tmp/.", "C:/name", "/tmp/.."})
        assert(pagePath(false, false, "", dir).empty());
    assert(pagePath(false, true, "", "/run/user/1000").empty());
    assert(pagePath(true, false, "", "/run/user/1000") == "/lab/hypxr-eyes");
    assert(pagePath(true, true, "Z:\\lab\\runs\\r41", "/runtime") == "/lab/runs/r41/hypxr-eyes");
    for (auto p : {"", "/lab/runs/r", "/lab/runs/r1/..", "Z:\\runtime", "/lab/runs/r41/../../real"})
        assert(pagePath(true, true, p, "/runtime").empty());

    Page p{0x53455948, 1, 42, 1, 0, {.025f, .02f, .7f}, {.095f, .02f, .7f}, {}};
    assert(!snapshot(nullptr));
    auto ok = snapshot(&p);
    assert(ok && ok->tracked && ok->sequence == 42 && near(ok->midpoint.x, .06f));
    p.flags = 0;
    assert(snapshot(&p) && !snapshot(&p)->tracked);
    p.sequence = 43;
    assert(!snapshot(&p));
    p.sequence = 44;
    ++p.version;
    assert(!snapshot(&p));
    --p.version;
    ++p.magic;
    assert(!snapshot(&p));
    --p.magic;
    p.right = p.left;
    assert(!snapshot(&p));
    p.right.x += .005f;
    assert(snapshot(&p));
    p.right.z = -.1f;
    assert(!snapshot(&p));
    p.right.z = std::numeric_limits<float>::quiet_NaN();
    assert(!snapshot(&p));
}

void latching() {
    Tracker t;
    auto frame = [&](unsigned pair, Sample sample, double now, bool aim = false) {
        return t.begin(pair, false, aspect, aim, setup, sample, now);
    };
    auto first = frame(1, input(1), 0);
    assert(first.reset && first.x == 0 && first.scale == 1);
    assert(frame(2, input(1), .6).x == 0 && t.status() == Status::missing);
    assert(frame(3, input(2), .61).x == 0 && t.status() == Status::tracked);
    auto live = frame(4, input(3), 1.02);
    assert(near(live.x, .12f / .597f) && near(live.y, .05f * aspect / .597f) && near(live.scale, 1.1f));
    assert(!live.reset);
    auto different = input(4);
    different.midpoint.x *= -1;
    assert(frame(4, different, 1.05, true).x == live.x);
    assert(frame(3, different, 1.06).x == 0);
    auto aim = frame(5, input(5), 1.17, true);
    assert(near(aim.x, live.x / 2) && aim.scale == live.scale);
    aim = frame(6, input(6), 1.34, true);
    assert(aim.x == 0 && aim.y == 0 && aim.scale == live.scale);
    assert(frame(7, input(7), 1.65).x == live.x);
    assert(frame(8, input(8, false), 1.66).x == live.x && t.status() == Status::held);
    assert(frame(9, input(9, false), 5.66).x == live.x);
    assert(frame(10, input(9, false), 8.67).x == live.x && t.status() == Status::missing);
    auto lost = t.begin(11, false, aspect, false, setup, {}, 9.09);
    assert(lost.x == 0 && lost.scale == 1);
    t.suspend();
    assert(t.status() == Status::off);
    assert(frame(13, input(14), 10).x == 0);
    auto capped = project(setup, aspect, {1, 1, 2}, setup.rest(), 1);
    assert(near(capped.x, .4f / .597f) && capped.y == .9f && near(capped.scale, 1 + .2f / .6f));
    Panel malformed = setup;
    malformed.width = std::numeric_limits<float>::quiet_NaN();
    assert(t.begin(14, false, aspect, false, malformed, input(15), 11).x == 0);
}

void calibration() {
    Tracker t;
    unsigned i = 0;
    auto step = [&](double now, Action a = Action::none) {
        ++i;
        return t.begin(i, false, aspect, false, setup, input(i), now, a);
    };
    step(0);
    step(.01, Action::measure);
    for (unsigned j = 1; j <= 26; ++j)
        step(j / 30.);
    assert(t.status() == Status::measuring && !t.takeCentre());
    for (unsigned j = 27; j <= 32; ++j)
        step(j / 30.);
    auto c = t.takeCentre();
    assert(c && near(c->x, .06f) && near(c->z, .66f) && !t.takeCentre());
    auto centred = step(1.1);
    assert(near(centred.x, 0) && near(centred.scale, 1));
    auto clear = step(1.2, Action::clear);
    assert(clear.reset && near(clear.x, .12f / .597f) && t.takeCentre() == Point{});
    step(1.3, Action::measure);
    // Re-reading one value cannot count as additional calibration samples.
    for (unsigned j = 0; j < 30; ++j)
        t.begin(++i, false, aspect, false, setup, input(100), 1.4 + j * .02);
    assert(!t.takeCentre());
    step(6.5);
    assert(t.status() == Status::timedOut && !t.takeCentre());
}
} // namespace
int main() {
    pages();
    latching();
    calibration();
}
