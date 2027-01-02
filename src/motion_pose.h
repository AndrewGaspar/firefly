#pragma once
#include "fg_camera.h"

namespace fg::pose {
// Streamline supplies cameraPos, cameraUp, cameraRight and cameraFwd.
// Keep the absolute positions separate until we form a relative transform.
using V = std::array<double, 3>;
inline double dot(V a, V b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
inline V cross(V a, V b) {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}
struct View {
    V position, axis[3];
    bool load(const Camera& left, const Camera& right) {
        const auto& p = right.matrices[0];
        // A common off-axis shift can put both eyes left of centre.
        if (left.reset == 1 || right.reset == 1 ||
            !(p[8] > left.matrices[0][8] && p[11] == 1 && p[15] == 0 &&
              std::abs(p[0]) > .01 && std::abs(p[5]) > .01 &&
              std::abs(p[14]) > 1e-7))
            return false;
        for (const auto& value : p)
            if (!std::isfinite(value)) return false;
        V delta;
        for (int i = 0; i < 3; i++) {
            for (int j = 1; j <= 3; ++j)
                if (!(std::abs(left.basis[j][i] - right.basis[j][i]) < 1e-4f)) return false;
            position[i] = right.basis[0][i];
            delta[i] = (position[i] - left.basis[0][i]) * p[0];
            axis[0][i] = right.basis[2][i];
            axis[1][i] = right.basis[1][i];
            axis[2][i] = right.basis[3][i];
        }
        for (int i = 0; i < 3; i++)
            for (int j = 0; j <= i; j++)
                if (!(std::abs(dot(axis[i], axis[j]) - (i == j)) < 1e-4)) return false;
        const double baseline = std::sqrt(dot(delta, delta));
        if (!(baseline > 1e-5 && std::abs(dot(delta, axis[0])) > .999 * baseline)) return false;
        // Resolve handedness from the actual translations rather than
        // assuming the engine's camera X axis is visually rightward.
        if (dot(delta, axis[0]) < 0) {
            for (double& v : axis[0])
                v = -v;
        }
        if (dot(cross(axis[2], axis[0]), axis[1]) < 0) {
            for (double& v : axis[1])
                v = -v;
        }
        return true;
    }
};

inline bool stable(float (&out)[16], const Camera& left, const Camera& right, const Camera& prevLeft,
                   const Camera& prevRight, unsigned w, unsigned h) {
    View a{}, b{};
    if (!w || !h || !a.load(left, right) || !b.load(prevLeft, prevRight)) return false;
    const auto& p = right.matrices[0];
    const auto& q = prevRight.matrices[0];
    // Row-vector inverse projection, relative view transform and prior
    // projection. Subtract positions before multiplying in double.
    double m[16]{};
    for (int i = 0; i < 4; i++) {
        const double z = i == 3, k = ((i == 2) - z * p[10]) / p[14];
        const double x = ((i == 0) - z * p[8]) / p[0], y = ((i == 1) - z * p[9]) / p[5];
        V d{};
        for (int j = 0; j < 3; ++j)
            d[j] =
                x * a.axis[0][j] + y * a.axis[1][j] + z * a.axis[2][j] + k * (a.position[j] - b.position[j]);
        const double oldZ = dot(d, b.axis[2]);
        m[4 * i] = dot(d, b.axis[0]) * q[0] + oldZ * q[8];
        m[4 * i + 1] = dot(d, b.axis[1]) * q[5] + oldZ * q[9];
        m[4 * i + 2] = oldZ * q[10] + k * q[14];
        m[4 * i + 3] = oldZ;
    }
    // Only allow a subpixel adjustment relative to the supplied transform.
    const auto& supplied = right.matrices[3];
    for (const auto& value : supplied)
        if (!std::isfinite(value)) return false;
    // The 0.5 pixel bound at representative depths includes the factor
    // of 0.5 in the conversion from clip coordinates to screen UV.
    for (double z : {1., 4., 40.})
        for (double x : {-.8, .8})
            for (double y : {-.8, .8}) {
                auto project = [&](const auto& matrix, int j) {
                    return x * matrix[j] + y * matrix[j + 4] + (p[10] + p[14] / z) * matrix[j + 8] +
                           matrix[j + 12];
                };
                const double u = project(m, 3), v = project(supplied, 3);
                if (!(u > .5 && v > .5)) return false;
                for (int j = 0; j < 2; j++)
                    if (!(std::abs(project(m, j) / u - project(supplied, j) / v) * (j ? h : w) <= 1.0))
                        return false;
            }
    for (double f : m)
        if (!(std::abs(f) < 1e6)) return false;
    for (int i = 0; i < 16; i++)
        out[i] = static_cast<float>(m[i]);
    return true;
}
} // namespace fg::pose
