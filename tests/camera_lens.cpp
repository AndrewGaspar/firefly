// Portable checks for the engines' row-vector lens transform.
#include "../src/eye_camera.h"
#include "../src/world_lens.h"
#include <cassert>
#include <cstring>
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
void worldLensTest() {
    for (float separation : {.003f, .006f, .02f, .08f})
        for (float zoom : {.75f, 1.14028f, 4.166667f})
            for (unsigned index : {0u, 1u}) {
                Frame f{12 + index, 6, index, true};
                f.separation = separation;
                f.convergence = 3.f;
                auto eye = fixture(zoom);
                eye.jitter.x = eye.projection[8];
                const auto m = lens(f, eye.projection[0]);
                assert(offset(eye, f, rebuild, m));
                auto stripped = eye;
                stripped.lensTransform = {1.f, 1.f, 0.f, 0.f};
                stripped.jitter = {};
                auto copy = stripped;
                assert(restoreWorldLens(copy, eye, f));
                assert(!restoreWorldLens(copy, eye, f));
                assert(copy.lensTransform.z == -m.shift);
                copy.lensTransform.z = 0;
                assert(!std::memcmp(&stripped, &copy, sizeof copy));
                copy.lensTransform.z = -m.shift;
                rebuild(&copy, &copy.position);
                for (float u : {-.95f, -.2f, 0.f, .3f, .95f})
                    for (float z : {.5f, 1.f, 3.f, 20.f}) {
                        float ray = u / eye.projection[0], x = ray * z + eye.position.x;
                        float projected = (x * copy.worldToClip[0] + copy.worldToClip[12]) / z
                                        + copy.worldToClip[8];
                        assert(close(projected, u + m.shift));
                    }
                auto bad = stripped;
                bad.position.y += 1;
                assert(!restoreWorldLens(bad, eye, f));
                bad = stripped;
                bad.jitter.x = .0001f;
                assert(!restoreWorldLens(bad, eye, f));
                bad = stripped;
                bad.lensTransform.z = .001f;
                assert(!restoreWorldLens(bad, eye, f));
                bad = stripped;
                bad.rest[0x10] |= 0x40;
                assert(!restoreWorldLens(bad, eye, f));
                bad = stripped;
                bad.up.z += .01f;
                assert(!restoreWorldLens(bad, eye, f));
                bad = stripped;
                auto stale = f;
                stale.separation = 0;
                assert(!restoreWorldLens(bad, eye, stale));
                stale = f;
                stale.pair = 0;
                assert(!restoreWorldLens(bad, eye, stale));
                stale = f;
                stale.eye ^= 1;
                assert(!restoreWorldLens(bad, eye, stale));
                stale = f;
                stale.stereo = false;
                assert(!restoreWorldLens(bad, eye, stale));
                stale = f;
                stale.retired = true;
                assert(!restoreWorldLens(bad, eye, stale));
                assert(!std::memcmp(&bad, &stripped, sizeof bad));
            }
}
void inputExtentTest() {
    InputExtents sizes{};
    auto resize = [&](uint64_t pair, unsigned lw, unsigned rw) {
        Frame left{2 * pair - 2, pair, 0, true};
        Frame right{left.number + 1, pair, 1, true};
        sizes.record(right, rw, 2160);
        assert(!sizes.suppress(right));
        sizes.record(left, lw, 2160);
        assert(!sizes.suppress(left));
        return sizes.suppress(right);
    };
    assert(!resize(1, 3840, 3840));
    assert(resize(2, 3840, 2880));
    assert(sizes.resetHistory({4, 3, 0, true}));
    assert(sizes.resetHistory({5, 3, 1, true}));
    assert(!sizes.resetHistory({6, 4, 0, true}));
    for (unsigned i = 3; i < 100; ++i)
        assert(!resize(i, 2880, 2840));
    assert(!resize(100, 2880, 2880));
    assert(resize(145, 2880, 3840));
    sizes = {};
    Frame left{298, 150, 0, true}, right{299, 150, 1, true};
    sizes.record(left, 3840, 2160);
    assert(!sizes.suppress(right));
    sizes.record(right, 3840, 1920);
    assert(sizes.suppress(right));
    assert(!sizes.suppress({331, 166, 1, true}));
    assert(!sizes.suppress({299, 150, 1, false}));
}
void jitterTest() {
    Camera previous{};
    previous.jitter = {.25f / 1920, -.31f / 1080, 0.f, 0.f};
    for (float jitter : {-.375f, -.125f, .125f, .375f}) {
        auto c = fixture();
        const unsigned frame = jitter == -.375f ? 3 : jitter == -.125f ? 5 : jitter == .125f ? 4 : 6;
        c.jitter = {jitter / 1920, c.lensTransform.w, haltonX(frame - 1) / 1920, .18f / 1080};
        c.lensTransform.z = -2.f * jitter / 3840.f;
        rebuild(&c, nullptr);
        pairJitter(c, &previous, frame);
        assert(close(c.jitter.x * 1920, std::copysign(.25f, std::abs(jitter) > .25f ? jitter : -jitter)));
        assert(c.jitter.y == c.lensTransform.w);
        assert(c.jitter.z == previous.jitter.x && c.jitter.w == previous.jitter.y);
        Frame f{22, 7, 0, true, false, false, .006f, 3.f};
        assert(offset(c, f, rebuild, lens(f, c.projection[0])));
        assert(close(c.projection[8], c.jitter.x - .006f));
        assert(close(c.stableProjection[8], c.projection[8]));
        assert(close(c.otherProjection[8], -.006f));
    }
    auto c = fixture();
    c.projection[8] = c.lensTransform.z = 0;
    c.jitter = {0.f, c.lensTransform.w, -.35f, .15f};
    pairJitter(c, nullptr, 0);
    assert(c.jitter.z == 0.f && c.jitter.w == c.jitter.y);
    // Walk both possible starting parities across a sequence wrap, a
    // resolution change and a cut. Check coverage on each half pixel.
    for (unsigned start : {0u, 1u}) {
        unsigned positive = 0, negative = 0;
        float sum = 0.f;
        for (unsigned i = 0; i < 1024; ++i) {
            const unsigned n = 2 * i + start;
            const float width = (i < 450) ? 3840.f : 2560.f;
            auto sample = fixture();
            sample.jitter = {haltonX(n) * 2 / width, sample.lensTransform.w,
                             haltonX(n - 1) * 2 / width, 0.f};
            sample.lensTransform.z = -sample.jitter.x;
            rebuild(&sample, nullptr);
            const bool cut = !i || i == 450 || i == 777;
            pairJitter(sample, cut ? nullptr : &previous, n);
            assert(sample.jitter.z == (cut ? sample.jitter.x : previous.jitter.x));
            assert(sample.jitter.w == (cut ? sample.jitter.y : previous.jitter.y));
            const float x = sample.jitter.x * width / 2;
            assert(std::abs(x) < .5f);
            sum += x;
            positive += x > 0;
            negative += x < 0;
            previous = sample;
        }
        assert(positive > 505 && negative > 505 && std::abs(sum) < 2.f);
    }
}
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
    inputExtentTest();
    jitterTest();
    worldLensTest();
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
