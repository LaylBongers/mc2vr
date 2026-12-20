// Small double-precision 3-vector / 3x3 math for the feature builder and the
// forward kinematics (row-major, column vectors: v' = M v).
#pragma once

#include <cmath>

namespace mc2vr::poser {

struct V3 {
    double x = 0, y = 0, z = 0;
};
inline V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline V3 operator*(V3 a, double s) { return {a.x * s, a.y * s, a.z * s}; }
inline double dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline V3 cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline V3 normalized(V3 a) { return a * (1.0 / std::sqrt(dot(a, a))); }

struct M3 {
    double m[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    V3 col(int c) const { return {m[0][c], m[1][c], m[2][c]}; }
    static M3 from_cols(V3 a, V3 b, V3 c)
    {
        M3 r;
        const V3 v[3] = {a, b, c};
        for (int j = 0; j < 3; j++) {
            r.m[0][j] = v[j].x;
            r.m[1][j] = v[j].y;
            r.m[2][j] = v[j].z;
        }
        return r;
    }
    static M3 rows(double a, double b, double c, double d, double e, double f, double g, double h, double i)
    {
        M3 r;
        r.m[0][0] = a, r.m[0][1] = b, r.m[0][2] = c;
        r.m[1][0] = d, r.m[1][1] = e, r.m[1][2] = f;
        r.m[2][0] = g, r.m[2][1] = h, r.m[2][2] = i;
        return r;
    }
};
inline M3 operator*(const M3 &a, const M3 &b)
{
    M3 r;
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) r.m[i][j] = a.m[i][0] * b.m[0][j] + a.m[i][1] * b.m[1][j] + a.m[i][2] * b.m[2][j];
    return r;
}
inline V3 operator*(const M3 &a, V3 v)
{
    return {a.m[0][0] * v.x + a.m[0][1] * v.y + a.m[0][2] * v.z, a.m[1][0] * v.x + a.m[1][1] * v.y + a.m[1][2] * v.z,
            a.m[2][0] * v.x + a.m[2][1] * v.y + a.m[2][2] * v.z};
}
inline M3 transpose(const M3 &a)
{
    M3 r;
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) r.m[i][j] = a.m[j][i];
    return r;
}
inline M3 rot_y(double a)
{
    const double c = std::cos(a), s = std::sin(a);
    return M3::rows(c, 0, s, 0, 1, 0, -s, 0, c);
}

// Quaternion xyzw (normalised first; zero -> identity).
inline M3 quat_to_mat(const float q[4])
{
    double x = q[0], y = q[1], z = q[2], w = q[3];
    const double n = std::sqrt(x * x + y * y + z * z + w * w);
    if (n < 1e-12) return M3{};
    x /= n, y /= n, z /= n, w /= n;
    return M3::rows(1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w),  //
                    2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w),  //
                    2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y));
}

inline void mat_to_quat(const M3 &M, float q[4])
{
    const auto &R = M.m;
    const double t = R[0][0] + R[1][1] + R[2][2];
    double x, y, z, w;
    if (t > 0) {
        const double s = std::sqrt(t + 1.0) * 2;
        x = (R[2][1] - R[1][2]) / s, y = (R[0][2] - R[2][0]) / s, z = (R[1][0] - R[0][1]) / s, w = 0.25 * s;
    } else if (R[0][0] > R[1][1] && R[0][0] > R[2][2]) {
        const double s = std::sqrt(1.0 + R[0][0] - R[1][1] - R[2][2]) * 2;
        x = 0.25 * s, y = (R[0][1] + R[1][0]) / s, z = (R[0][2] + R[2][0]) / s, w = (R[2][1] - R[1][2]) / s;
    } else if (R[1][1] > R[2][2]) {
        const double s = std::sqrt(1.0 + R[1][1] - R[0][0] - R[2][2]) * 2;
        x = (R[0][1] + R[1][0]) / s, y = 0.25 * s, z = (R[1][2] + R[2][1]) / s, w = (R[0][2] - R[2][0]) / s;
    } else {
        const double s = std::sqrt(1.0 + R[2][2] - R[0][0] - R[1][1]) * 2;
        x = (R[0][2] + R[2][0]) / s, y = (R[1][2] + R[2][1]) / s, z = 0.25 * s, w = (R[1][0] - R[0][1]) / s;
    }
    q[0] = (float)x, q[1] = (float)y, q[2] = (float)z, q[3] = (float)w;
}

} // namespace mc2vr::poser
