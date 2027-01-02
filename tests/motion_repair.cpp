// Compare the shader's scalar transfer against independent pinhole projections.
#include "../src/motion_repair.h"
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
    b.matrices[3][10] = std::numeric_limits<float>::quiet_NaN();
    assert(!ready());
}
} // namespace

int main() {
    transfer();
    slantedSurface();
    guards();
}
