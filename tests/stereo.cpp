// Compile natively, without D3D or a game, to exercise the actual shader's
// epipolar search against synthetic depth profiles.
#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <vector>
#include "../src/pairing.h"

using std::abs;
using std::ceil;
using std::floor;
using std::max;
using std::min;

int renderWidth;
float halfCrossed = 0.015f;
float depthScale, depthBias, convergence = 3.0f, halfSeparation = 0.01f;
std::vector<float> row;

float saturate(float v) { return std::clamp(v, 0.f, 1.f); }
float sampleDepth(int x, int) { return row[std::clamp(x, 0, renderWidth - 1)]; }
#include "../shaders/reproject.hlsli"
#include "../shaders/neural_blend.hlsli"

void testNeuralWeights() {
    // Exercise the same arithmetic compiled by DXC in the optional build.
    assert(backgroundWeight(1.f / 255) == 1.f);
    assert(backgroundWeight(5.f / 255) == 0.f);
    for (unsigned look = 0; look < 3; ++look) {
        float last = 0, coverage = 1;
        for (int i = 0; i <= 1023; ++i) {
            float distance = float(i) / 1023;
            float applied = distance * correctionWeight(distance, look);
            // Larger corrections can be attenuated but must not reverse.
            assert(applied >= last && applied <= distance);
            if (look == 2 || distance <= .065f) assert(applied == distance);
            last = applied;
            auto weight = backgroundWeight(distance);
            assert(weight <= coverage && weight >= 0);
            coverage = weight;
        }
    }
    assert(correctionWeight(.5f, 0) < correctionWeight(.5f, 1));
    assert(correctionWeight(.5f, 1) < correctionWeight(.5f, 2));
}

float raw(float inverseZ) { return (inverseZ - depthBias) / depthScale; }
float sourcePixel(int target, int eye) {
    return reproject((target + 0.5f) / renderWidth, 0, eye).u * renderWidth - 0.5f;
}

void plane(float inverseZ, float displacement) {
    row.assign(renderWidth, raw(inverseZ));
    for (int eye : {-1, 1}) {
        for (int x = 0; x < renderWidth; ++x) {
            float p = sourcePixel(x, eye);
            assert(p > -0.5f && p < renderWidth - 0.5f);
            // No repeated samples along the periphery of a flat surface.
            if (x > 0) assert(p - sourcePixel(x - 1, eye) > 0.49f);
            float margin = 3 * max(abs(halfSeparation), halfCrossed) * renderWidth;
            if (min(x, renderWidth - 1 - x) >= margin)
                assert(abs(p - x + eye * displacement * renderWidth) < 0.003f);
        }
    }
}

void testPairs() {
    using stereo::Action;
    stereo::Pairing p;
    eyes::Frame left{100, 3, 0, true, true, false, .020f, 3.f};
    auto right = [](eyes::Frame f) {
        ++f.number;
        f.eye = 1;
        return f;
    };
    assert(p.next(left).action == Action::flat);
    auto first = p.next(right(left));
    assert(first.action == Action::pair && !first.swap);
    assert(first.left == 100 && first.right == 101);
    for (int i = 0; i < 1000; ++i) {
        left.number += 2;
        ++left.pair;
        left.swap = !left.swap;
        left.reset = false;
        auto repeat = p.next(left);
        assert(repeat.action == Action::repeat && repeat.swap != left.swap);
        assert(repeat.left + 2 == left.number && repeat.right + 1 == left.number);
        auto pair = p.next(right(left));
        assert(pair.action == Action::pair && pair.swap == left.swap);
        assert(pair.left == left.number && pair.right == left.number + 1);
    }
    left.reset = true;
    left.number += 2;
    ++left.pair;
    // Scene changes and cancelled callbacks cannot recycle an older eye.
    assert(p.next(left).action == Action::flat);
    assert(p.next({}).action == Action::flat);
    assert(p.next(right(left)).action == Action::flat);
    for (int i = 0; i < 7; ++i) {
        auto mismatch = right(left);
        switch (i) {
            case 0: ++mismatch.number; break;
            case 1: ++mismatch.pair; break;
            case 2: mismatch.swap = !left.swap; break;
            case 3: mismatch.convergence += .1f; break;
            case 4: mismatch.separation += .01f; break;
            case 5: mismatch.reset = false; break;
            case 6: mismatch.stereo = false; break;
        }
        assert(p.next(left).action == Action::flat);
        assert(p.next(mismatch).action == Action::flat);
    }
    p.next(left);
    p.clear();
    assert(p.next(right(left)).action == Action::flat);

    // Neither an eye ID nor a pair ID may alias an old low-word match.
    left.number = UINT32_MAX;
    left.pair = UINT32_MAX;
    left.reset = false;
    p.clear();
    assert(p.next(left).action == Action::flat);
    auto across = p.next(right(left));
    assert(across.action == Action::pair && across.right == UINT64_C(0x100000000));
    left.number += 2;
    ++left.pair;
    assert(p.next(left).action == Action::repeat);
    auto stale = right(left);
    stale.pair = 0;
    assert(p.next(stale).action == Action::flat);

    // A resize between eyes also invalidates the previously completed pair.
    p.next(left);
    assert(p.next(right(left)).action == Action::pair);
    p.clear();
    left.number += 2;
    ++left.pair;
    assert(p.next(left).action == Action::flat);
    assert(p.next(right(left)).action == Action::pair);

    // Preserve both displayed frames and their eye order through a DLSS
    // rebuild, even if swap changed on that same pair.
    const auto old = left;
    left.swap = !left.swap;
    left.number += 2;
    ++left.pair;
    assert(p.next(left).action == Action::repeat);
    auto mixed = right(left);
    mixed.suppress = true;
    auto held = p.next(mixed);
    assert(held.action == Action::repeat && held.pair == old.pair && held.swap == old.swap);
    assert(held.left == old.number && held.right == old.number + 1);
    left.number += 2;
    ++left.pair;
    auto following = p.next(left);
    assert(following.action == Action::repeat && following.pair == old.pair);
    assert(following.left == old.number && following.right == old.number + 1);
    // Even a bad stream of suppression requests cannot hold indefinitely.
    mixed = right(left);
    mixed.suppress = true;
    auto recovered = p.next(mixed);
    assert(recovered.action == Action::pair && recovered.pair == left.pair);
    assert(recovered.left == left.number && recovered.right == left.number + 1);
    assert(recovered.swap == left.swap);
}

int main() {
    testNeuralWeights();
    testPairs();
    // A clean scene must move fully. Black and white overlays provide a
    // tight bound, including translucent antialiased edges. An arbitrary
    // tint can only provide a lower bound on the actual opacity.
    for (int i = 0; i <= 255; ++i) {
        float background = i / 255.f;
        assert(opacityBound(background, background) == 0);
        for (float alpha : {0.f, 0.1f, 0.5f, 0.9f, 1.f}) {
            for (float tint : {0.f, 0.3f, 1.f}) {
                float base = background + (tint - background) * alpha;
                float bound = opacityBound(base, background);
                assert(bound >= 0 && bound <= alpha + 1e-6f);
                if ((tint == 1 && background < .75f) || (tint == 0 && background > .25f))
                    assert(alpha - bound < .0081f);
                for (float eye : {0.f, .4f, 1.f}) {
                    float composite = saturate(base + (eye - background) * (1 - bound));
                    if (alpha == 0) assert(abs(composite - eye) < 1e-6f);
                }
            }
        }
    }

    for (bool reverse : {false, true}) {
        depthScale = reverse ? 10.f : -10.f;
        depthBias = reverse ? 0.f : 10.f;
        for (int width : {853, 1280, 1920, 3840}) {
            renderWidth = width;
            plane(0, -halfSeparation);
            plane(1.f / convergence, 0.f);
            plane(2.f / convergence, 0.006f);
            for (float limit : {0.0025f, 0.01f, 0.025f}) {
                halfCrossed = limit;
                plane(10, limit * 0.29f / (limit + 0.29f));
            }
            halfCrossed = 0.015f;
            halfSeparation = 0.04f;
            plane(0, -halfSeparation);
            halfSeparation = 0.01f;
        }

        // A foreground strip spans [400,600). Its left-eye projection
        // moves right 6 pixels. The revealed background on its left and
        // the occluded region on its right require different treatment.
        renderWidth = 1000;
        row.assign(renderWidth, raw(0));
        std::fill(row.begin() + 400, row.begin() + 600, raw(2.f / convergence));
        for (int x = 0; x < renderWidth; ++x) {
            float l = sourcePixel(x, 1);
            float r = sourcePixel(999 - x, -1);
            assert(abs(l + r - 999) < 0.01f);
            if (x < 406) assert(l < 400);
            else if (x < 606) assert(abs(l - (x - 6)) < 0.01f);
            else if (x < 955) assert(abs(l - (x + 10)) < 0.01f);
        }

        // In a large 4K disocclusion the old eight-texel limit extended
        // one source column across 50+ pixels. Sample continuously while
        // retaining an edge reference to attenuate reflected features.
        renderWidth = 3840;
        halfCrossed = .01f;
        row.assign(renderWidth, raw(0));
        std::fill(row.begin() + 1000, row.begin() + 2200, raw(3));
        for (int x = 964; x < 1032; ++x) {
            auto p = reproject((x + 0.5f) / renderWidth, 0, 1);
            float distance = sourcePixel(x - 1, 1) - sourcePixel(x, 1);
            assert(distance > .12f && distance < .51f);
            assert(p.neighbour > p.u && p.neighbour * renderWidth <= 1000);
        }
        assert(edgeWeight(0.01f) == 0);
        assert(edgeWeight(.4f) >= .79f);
        // Don't borrow a nearby object across a thin strip of background.
        std::fill(row.begin() + 960, row.begin() + 990, raw(3));
        auto rejected = reproject(1025.5f / renderWidth, 0, 1);
        assert(rejected.u * renderWidth >= 990 && rejected.u * renderWidth < 1000);
        halfCrossed = .015f;
    }
    std::puts("Stereo projection tests passed");
}
