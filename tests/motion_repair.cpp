// Compare the shader's scalar transfer against independent pinhole projections.
#include "../src/motion_repair.h"
#include <algorithm>
#include <cassert>
#include <cmath>

using std::abs;
#include "../shaders/motion_repair.hlsli"

namespace {
constexpr float separation = .006f, convergence = 3.f, p00 = -1.55f;

// Ray at camera coordinates X,Z. Return unit-interval horizontal position.
double project(double x, double z, int eye) {
    const double shift = eye * separation;
    const double baseline = shift * convergence / p00;
    return .5 + .5 * (p00 * (x - baseline) / z + shift);
}

void headTravel() {
    // Independent world-to-UV projection. The engine leaves the physical
    // baseline fixed, changing both focal length and distance from the glass.
    struct Head {
        double x, y;
        float k;
        double depth(double z) const { return z - (1. - k) * convergence; }
        double u(double worldX, double z, int eye) const {
            const double shift = x + eye * separation;
            return .5 + .5 * (p00 * k * (worldX - shift * convergence / p00) / depth(z) + shift);
        }
        double v(double worldY, double z) const {
            constexpr double p11 = 2.4;
            return .5 - .5 * (p11 * k * (worldY - y * convergence / p11) / depth(z) + y);
        }
    };
    const Head previous{.12, -.2, .99f};
    for (const auto cur : {Head{-.21, .03, 1.02f}, Head{-.1, -.2, .99f},
                           Head{.12, .15, .99f}, Head{.12, -.2, 1.03f}}) {
        for (double z : {1., 3., 5.5, 20.}) {
            const auto left = cur.u(.05, z, -1), right = cur.u(.05, z, 1);
            const auto d = disparityUV(separation, convergence * cur.k, 1 / cur.depth(z));
            assert(abs(left - right - d) < 1.e-7);
            if (z == convergence) {
                assert(abs(right - previous.u(.05, z, 1)) < 1.e-7);
                assert(abs(cur.v(.08, z) - previous.v(.08, z)) < 1.e-7);
            }
            const auto previousW = previous.depth(z) / cur.depth(z);
            const auto delta = motionDeltaUV(separation, convergence * cur.k, 1 / cur.depth(z),
                                             previousW, previous.k / cur.k);
            for (double dz : {-.005, 0., .005}) {
                const double oldZ = z + dz;
                const auto leftMove = previous.u(.06, oldZ, -1) - left;
                const auto rightMove = previous.u(.06, oldZ, 1) - right;
                const auto axial = axialDeltaUV(separation * convergence * previous.k, 3840,
                                                1 / previous.depth(z), 1 / previous.depth(oldZ),
                                                1 / previous.depth(oldZ));
                assert(abs(leftMove + delta + axial - rightMove) < 1.e-7);
            }
        }
    }
}

void transfer() {
    for (float z : {.45f, 1.f, 3.f, 5.65f, 10.f, 100.f}) {
        for (double x : {-.32 * z, 0., .32 * z}) {
            const double left = project(x, z, -1), right = project(x, z, 1);
            const float disparity = disparityUV(separation, convergence, 1 / z);
            assert(abs((left - right) - disparity) < 1.e-7);
            for (double yaw : {-.25, -.04, 0., .04, .25}) {
                // Previous pose combines a fast turn, a dolly, and object
                // motion parallel to the previous image plane.
                const double oldZ = z * std::cos(yaw) - x * std::sin(yaw) + .03;
                const double oldX = x * std::cos(yaw) + z * std::sin(yaw);
                const float delta = motionDeltaUV(separation, convergence, 1 / z, oldZ / z);
                for (double dx : {-.03, 0., .03}) {
                    const auto motionL = project(oldX + dx, oldZ, -1) - left;
                    const auto motionR = project(oldX + dx, oldZ, 1) - right;
                    assert(abs(motionL + delta - motionR) < 1.e-7);
                    const auto camera = project(oldX, oldZ, 1) - right;
                    const double error = (motionL + delta - camera) * 2560;
                    if (dx == 0) assert(!objectMoved(error * error));
                    if (dx != 0 && z < 10) assert(objectMoved(error * error));
                }
            }
        }
    }
}

void slantedSurface() {
    // A 10 cm camera pan beside a steep slope. A valid correspondence
    // rounds to 31 pixels from the right point, one cm farther in Z.
    constexpr float width = 2560, z = 1.f, sampledZ = 1.01f;
    const float disparity = width * disparityUV(separation, convergence, 1 / z);
    const float backError = std::round(disparity) -
                            width * disparityUV(separation, convergence, 1 / sampledZ);
    assert(abs(disparity - 30.72f) < .001f && sameSurface(1 / z, 1 / sampledZ, backError));
    const double x = .1;
    const double baseline = separation * convergence / p00;
    const double sampleX = baseline + sampledZ * ((x - baseline) / z + backError * 2 / (width * p00));
    assert(abs((project(sampleX, sampledZ, -1) - project(x, z, 1)) * width - 31) < .001);
    for (double dz : {0., .03}) {
        auto flow = [&](double point, double depth, int eye, double object = 0.) {
            return project(point - .1 + object, depth + dz, eye) - project(point, depth, eye);
        };
        const double camera = flow(x, z, 1);
        const double sourceCamera = flow(sampleX, sampledZ, 1) -
            motionDeltaUV(separation, convergence, 1 / sampledZ, (sampledZ + dz) / sampledZ);
        for (double object : {0., .01}) {
            const double left = flow(sampleX, sampledZ, -1, object);
            const double residual = (left - sourceCamera) * width;
            assert(objectMoved(residual * residual) == (object != 0));
            if (object == 0 && dz == 0) {
                assert(abs(camera * width - 198.4) < .001);
                assert(abs((camera - left) * width - 1.964) < .001);
            }
        }
    }
}

void axialTest() {
    constexpr float width = 2560.f, scale = separation * convergence;
    for (const float z : {1.f, 3.f, 6.f, 20.f}) {
        // Previous world depth differs from previous object depth. Verify
        // the reconstructed displacement against two independent cameras.
        for (const float dz : {-.025f, .025f}) {
            const float oldWorldZ = z + dz, oldObjectZ = z;
            const float leftMove = project(.28, oldObjectZ, -1) - project(.3, z, -1);
            const float rightMove = project(.28, oldObjectZ, 1) - project(.3, z, 1);
            const float cameraDelta = motionDeltaUV(separation, convergence, 1 / z, oldWorldZ / z);
            const float correction = axialDeltaUV(scale, width, 1 / oldWorldZ, 1 / oldObjectZ, 1 / oldObjectZ);
            assert(correction * dz < 0);
            assert(abs(leftMove + cameraDelta + correction - rightMove) < 1.e-7f);
        }
    }
    // A camera-followed subject stays at Z=6, while the camera moves
    // forward 15 cm. The inferred 0.187 px bias must cancel exactly.
    const float bias = motionDeltaUV(separation, convergence, 1 / 6.f, 6.15f / 6.f);
    assert(abs(bias * width - .18732f) < .001f);
    assert(abs(bias + axialDeltaUV(scale, width, 1 / 6.15f, 1 / 6.f, 1 / 6.f)) < 1.e-7f);
    assert(axialDeltaUV(scale, width, 1 / 6.15f, 1 / 6.f, 0) == 0);
    assert(axialDeltaUV(scale, width, 1 / 6.15f, 1 / 6.f, 1 / 5.f) == 0);
    assert(axialDeltaUV(scale, width, 1 / 6.15f, .4f, .4f) == 0);
    assert(axialDeltaUV(scale, width, 1.f, 1.06f, 1.06f) == 0);
    assert(smoothHistory(1, 1.01f) && !smoothHistory(1, 1.2f) && !smoothHistory(0, 0));
    assert(previousCoord(110, 2 / width, width, .25f, -.25f) == 111.5f);
    assert(previousCoord(85, -1 / width, width, -.25f, .25f) == 84.5f);
}

void subpixelTest() {
    auto square = [](double a) { return a * a; };
    constexpr double width = 2560;
    // A slow dolly towards a stationary surface can itself cause a
    // coherent subpixel left/right difference. The motion must also
    // depart from the left camera's own prediction.
    for (double z : {.6, 2., 10.}) {
        for (double ratio : {.993, 1., 1.007}) {
            auto velocity = [&](int eye, double displacement) {
                return width * (project(displacement, z * ratio, eye) - project(0, z, eye));
            };
            const double right = velocity(1, 0);
            const double inferredLeft = right -
                width * motionDeltaUV(separation, convergence, 1 / z, ratio);
            if (z == .6 && ratio != 1) assert(abs(velocity(-1, 0) - right) > .5);
            for (double noise : {-.02, 0., .02}) {
                const double left = velocity(-1, 0) + noise;
                assert(!slowCandidate(0, square(left - inferredLeft), square(left - right),
                                      std::max(square(left), square(right))));
            }
            // A lateral object motion gives the same extra flow to
            // both eyes. The held eye contains just its camera term.
            if (ratio == 1) {
                for (double pixels : {-.24, -.12, .12, .24}) {
                    const double dx = 2 * z * pixels / (width * p00);
                    const double left = velocity(-1, dx);
                    assert(slowCandidate(0, square(left - inferredLeft), square(left - right),
                                         square(left)));
                    assert(abs(right + left - inferredLeft - velocity(1, dx)) < 1.e-5);
                }
            }
        }
    }
    assert(axialValid(.018f, width, .2f, .2f, .2f));
    assert(!axialValid(.018f, width, .2f, .2f, 0));
    assert(!axialValid(.018f, width, .2f, .2f, .23f));
    assert(!slowCandidate(0, std::numeric_limits<float>::quiet_NaN(), .1f, .1f));
    // Leave the native data untouched if one test fails, even when
    // the other image has >.08 px of motion.
    assert(!slowCandidate(0, square(.003f), square(.2f), 1));
    assert(!slowCandidate(0, square(.2f), square(.02f), 1));
    assert(!slowCandidate(square(.031f), square(.2f), square(.2f), 1));
    assert(!slowCandidate(0, square(.2f), square(.2f), square(3.1f)));
    assert(coherentNeighbor(square(.005f), square(.125f)));
    assert(!coherentNeighbor(square(.05f), square(.125f)));
    assert(!coherentNeighbor(square(.003f), square(.01f)));
    for (unsigned i = 0; i <= 20; ++i) {
        const float mismatch = .001f * i;
        assert(!slowCandidate(0, square(.5f), square(mismatch), 1));
    }
}

void guards() {
    assert(cameraOnly(0) && cameraOnly(.25f) && !cameraOnly(.26f));
    assert(!objectMoved(.25f) && !objectMoved(1.f) && objectMoved(10000.f));
    assert(sameSurface(.2f, .201f, -.5f));
    assert(!sameSurface(.2f, .25f, .1f)); // occluding foreground
    assert(!sameSurface(.2f, .1f, .1f));  // disoccluded background
    assert(!sameSurface(.2f, .2f, 1.1f)); // failed round trip

    eyes::Frame l{71, 35, 0, true, false, false, separation, convergence};
    auto r = l;
    ++r.number;
    ++r.eye;
    fg::Camera a{};
    auto& p = a.matrices[0];
    p[0] = p00;
    p[8] = -separation;
    p[10] = 1.00005f;
    p[11] = 1;
    p[14] = -.240012f;
    a.scale[0] = a.scale[1] = 1;
    a.motion = 1;
    a.jitter[0] = .25f;
    a.jitter[1] = -.125f;
    for (int i = 0; i < 16; i += 5) a.matrices[3][i] = 1;
    auto b = a;
    b.matrices[0][8] = separation;
    b.matrices[3][12] = -.025f;
    fg::RepairConstants c{};
    auto ready = [&] { return repairConstants(c, l, r, a, b, 2560, 1440); };
    assert(ready() && c.width == 2560 && c.height == 1440);
    assert(c.jitterX == .25f && c.depthB == p[14] && c.clipToPrevious[12] == -.025f);
    l.swap = r.swap = true;
    assert(ready() && c.separation == separation);
    --l.number;
    assert(!ready());
    ++l.number;
    for (bool* flag : {&r.reset, &l.retired, &r.suppress}) {
        *flag = true;
        assert(!ready());
        *flag = false;
    }
    for (auto* flag : {&a.reset, &b.ortho, &b.dilated, &b.jittered, &a.is3D}) {
        *flag = 1;
        assert(!ready());
        *flag = 0;
    }
    a.scale[0] = -1;
    assert(!ready());
    a.scale[0] = 1;
    p[11] = -1;
    assert(!ready());
    p[11] = 1;
    assert(ready());
    assert(c.previousConvergence == convergence && c.previousScaleRatio == 1);
    l.headX = r.headX = -.1f;
    l.headY = r.headY = .15f;
    l.headScale = r.headScale = 1.125f;
    l.previousHeadScale = r.previousHeadScale = 1.1f;
    assert(!ready()); // camera still describes a centred head
    p[8] = l.headX - separation;
    b.matrices[0][8] = r.headX + separation;
    p[9] = b.matrices[0][9] = l.headY;
    assert(ready());
    assert(c.convergence == convergence * r.headScale);
    assert(c.previousConvergence == convergence * r.previousHeadScale);
    assert(c.previousScaleRatio == r.previousHeadScale / r.headScale);
    l.previousHeadScale = 1.f;
    assert(!ready());
    l.previousHeadScale = r.previousHeadScale;
    for (float invalid : {0.f, .49f, 1.51f, INFINITY, NAN}) {
        l.headScale = r.headScale = invalid;
        assert(!ready());
        l.headScale = r.headScale = 1.f;
        l.previousHeadScale = r.previousHeadScale = invalid;
        assert(!ready());
        l.previousHeadScale = r.previousHeadScale = 1.f;
    }
    assert(ready());
    b.matrices[3][10] = std::numeric_limits<float>::quiet_NaN();
    assert(!ready());
}
} // namespace

int main() {
    headTravel();
    transfer();
    slantedSurface();
    axialTest();
    subpixelTest();
    guards();
}
