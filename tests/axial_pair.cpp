#include "../src/axial_pair.h"
#include <cassert>

using namespace dlss::motion;
namespace {
void acceptance() {
    const eyes::Frame left{101, 51, 0, true, false, false, .006f, 3.f};
    const eyes::Frame right{102, 51, 1, true, false, false, .006f, 3.f};
    Lease slot;
    slot.epoch = 7;
    slot.left = true;
    slot.pending = 11;
    assert(!slot.accept(0, 0, 7, left, left, 1));
    assert(!slot.accept(11, 12, 7, left, left, 1)); // stale list
    assert(!slot.accept(12, 12, 7, left, left, 1)); // wrong pending token
    assert(!slot.accept(11, 11, 8, left, left, 1)); // resize
    assert(!slot.accept(11, 11, 7, left, right, 1));
    assert(!slot.accept(11, 11, 7, right, right, 1)); // still awaiting left
    for (auto flag : {&eyes::Frame::reset, &eyes::Frame::suppress, &eyes::Frame::retired, &eyes::Frame::swap,
                      &eyes::Frame::stereo}) {
        auto stale = left;
        stale.*flag = !bool(stale.*flag);
        assert(!slot.accept(11, 11, 7, stale, left, 1));
        assert(!slot.accept(11, 11, 7, left, stale, 1));
    }
    assert(!slot.accepted && !slot.acceptedAt);
    assert(slot.accept(11, 11, 7, left, left, 1));
    assert(!slot.accept(11, 11, 7, left, left, 2));
    slot.submitted(11, 4);
    assert(!slot.accept(11, 11, 7, left, left, 3)); // already submitted
    slot.left = false;
    slot.pending = 12;
    assert(!slot.usable(7, 3));
    assert(slot.accept(12, 12, 7, right, right, 4));
    assert(!slot.usable(7, 4));
    slot.submitted(12, 5);
    assert(slot.usable(7, 4));
    assert(slot.acceptedAt == 4);
    assert(!slot.accept(12, 12, 7, right, right, 5));
    assert(slot.acceptedAt == 4);
}

struct Counts {
    unsigned captured{}, history{};
};
Counts simulate(unsigned lag, bool history) {
    // Count every eye submission, but advance the private fence only when
    // we actually issued motion copies. A drop must not count as progress.
    Lease slots[3]{};
    uint64_t completed[4098]{}, signal{}, latest{};
    Counts counts;
    for (unsigned pair = 1; pair <= 2048; ++pair) {
        auto& cur = slots[pair % 3];
        auto& last = slots[(pair - 1) % 3];
        const auto i = 2 * pair - 1;
        const auto before = [&](unsigned submitted) {
            return completed[submitted > lag ? submitted - lag : 0];
        };
        if (!cur.idle(before(i - 1))) {
            completed[i] = completed[i + 1] = signal;
            continue;
        }
        cur = {};
        cur.pending = i;
        cur.accepted = 1;
        cur.submitted(i, ++signal);
        completed[i] = signal;
        cur.pending = i + 1;
        if (history && historyHeadroom(signal, before(i)) && latest + 1 == pair &&
            last.usable(0, 30 * pair)) {
            last.borrower = i + 1;
            ++counts.history;
        }
        cur.accepted = 3;
        cur.acceptedAt = 30 * pair;
        ++signal;
        for (auto& slot : slots) slot.submitted(i + 1, signal);
        completed[i + 1] = signal;
        latest = pair;
        ++counts.captured;
    }
    return counts;
}
void pressure() {
    assert(!historyHeadroom(3, UINT64_MAX));
    assert(!historyHeadroom(3, 4));
    assert(!historyHeadroom(4, 1));
    assert(historyHeadroom(4, 2));
    for (unsigned lag = 0; lag <= 8; ++lag) {
        auto base = simulate(lag, false), enhanced = simulate(lag, true);
        assert(enhanced.captured == base.captured);
        if (lag <= 4) assert(enhanced.captured == 2048);
        if (lag <= 2)
            assert(enhanced.history == 2047);
        else if (lag <= 4)
            assert(enhanced.history == 0);
    }
    Lease old;
    old.fence = 4;
    old.borrower = 15;
    assert(!old.idle(7)); // late consumer still owns the read
    old.submitted(15, 8);
    assert(!old.idle(7) && old.idle(8));
    assert(!historyHeadroom(10, 7) && historyHeadroom(10, 8));
}
void lifetimes() {
    Lease a;
    assert(a.idle(0));
    assert(!a.idle(UINT64_MAX) && !a.usable(0, 0));
    a.pending = 22;
    a.epoch = 101;
    a.accepted = 3;
    a.acceptedAt = 400;
    assert(!a.idle(1000) && !a.usable(101, 401));
    a.submitted(21, 50);
    assert(!a.idle(1000));
    a.submitted(22, 51);
    assert(a.idle(51) && !a.idle(50));
    assert(a.usable(101, 480)); // ordered but not necessarily CPU-retired
    assert(!a.usable(102, 480) && !a.usable(101, 481));
    a.left = true;
    assert(!a.usable(101, 401));
    a.left = false;
    for (unsigned m = 0; m < 3; ++m) {
        a.accepted = m;
        assert(!a.usable(101, 401));
    }
    a.accepted = 3;
    a.borrower = 76;
    assert(!a.usable(101, 401) && !a.idle(1000));
    a.submitted(77, 99);
    assert(!a.idle(1000));
    a.submitted(76, 100);
    assert(!a.idle(99) && a.idle(100));
}

void continuity() {
    eyes::Frame prev{101, 34, 0, true, false, true, .006f, 3};
    auto curr = prev;
    curr.number += 2;
    curr.pair++;
    assert(consecutive(prev, curr));
    curr.headX = -.1f;
    curr.headY = .12f;
    curr.headScale = 1.15f;
    assert(consecutive(prev, curr));
    auto stale = curr;
    stale.headX += .025f;
    assert(!sameView(stale, curr));
    curr.previousHeadScale = .99f;
    assert(!consecutive(prev, curr));
    curr.previousHeadScale = prev.headScale;
    for (auto field : {&eyes::Frame::reset, &eyes::Frame::suppress, &eyes::Frame::retired, &eyes::Frame::swap,
                       &eyes::Frame::stereo}) {
        curr.*field = !bool(curr.*field);
        assert(!consecutive(prev, curr));
        curr.*field = !bool(curr.*field);
    }
    ++curr.number;
    assert(!consecutive(prev, curr));
    --curr.number;
    ++curr.pair;
    assert(!consecutive(prev, curr));
    --curr.pair;
    ++curr.eye;
    assert(!consecutive(prev, curr));
    --curr.eye;
    curr.convergence = 3.1f;
    assert(!consecutive(prev, curr));
    fg::Camera c{};
    c.matrices[0][0] = -1.54f;
    c.matrices[0][5] = 1.34f;
    c.matrices[0][10] = 1.f;
    c.matrices[0][14] = -.24f;
    auto d = c;
    assert(stableLens(c, d));
    d.matrices[0][0] *= curr.headScale;
    d.matrices[0][5] *= curr.headScale;
    assert(!stableLens(c, d));
    assert(stableLens(c, d, prev.headScale, curr.headScale));
    d = c;
    d.matrices[0][0] = -1.530f;
    assert(stableLens(c, d));
    d.matrices[0][14] = -.1f;
    assert(!stableLens(c, d));
    d = c;
    d.matrices[0][10] = std::numeric_limits<float>::quiet_NaN();
    assert(!stableLens(c, d));
}
} // namespace

int main() {
    acceptance();
    pressure();
    lifetimes();
    continuity();
}
