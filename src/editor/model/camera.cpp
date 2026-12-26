#include "editor/model/camera.hpp"

#include <algorithm>
#include <cmath>

namespace mc2vr::editor {

namespace {

using V3 = std::array<float, 3>;

V3 sub(V3 a, V3 b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
V3 cross(V3 a, V3 b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }
float dot(V3 a, V3 b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
V3 norm(V3 a)
{
    float l = std::sqrt(dot(a, a));
    return l > 0 ? V3{a[0] / l, a[1] / l, a[2] / l} : a;
}

}  // namespace

Mat4 mat4_mul(const Mat4 &a, const Mat4 &b)
{
    Mat4 r{};
    for (int c = 0; c < 4; c++)
        for (int rr = 0; rr < 4; rr++) {
            float s = 0;
            for (int k = 0; k < 4; k++)
                s += a[std::size_t(k * 4 + rr)] * b[std::size_t(c * 4 + k)];
            r[std::size_t(c * 4 + rr)] = s;
        }
    return r;
}

std::array<float, 3> mat4_apply(const Mat4 &m, const std::array<float, 3> &p, float w)
{
    std::array<float, 4> o{};
    for (int r = 0; r < 4; r++)
        o[std::size_t(r)] = m[std::size_t(r)] * p[0] + m[std::size_t(4 + r)] * p[1] + m[std::size_t(8 + r)] * p[2] +
                            m[std::size_t(12 + r)] * w;
    if (w != 0.f && o[3] != 0.f && o[3] != 1.f)
        return {o[0] / o[3], o[1] / o[3], o[2] / o[3]};
    return {o[0], o[1], o[2]};
}

void OrbitCamera::frame(const std::array<double, 6> &b)
{
    target = {float((b[0] + b[3]) / 2), float((b[1] + b[4]) / 2), float((b[2] + b[5]) / 2)};
    float r = 0.5f * std::sqrt(float((b[3] - b[0]) * (b[3] - b[0]) + (b[4] - b[1]) * (b[4] - b[1]) +
                                     (b[5] - b[2]) * (b[5] - b[2])));
    distance = std::max(0.05f, r / std::sin(fov_y / 2) * 1.05f);
}

void OrbitCamera::orbit(float dx, float dy)
{
    yaw -= dx * 0.008f;
    pitch = std::clamp(pitch + dy * 0.008f, -1.55f, 1.55f);
}

void OrbitCamera::pan(float dx, float dy, int viewport_height)
{
    V3 f = norm(sub(target, eye()));
    V3 right = norm(cross(f, {0, 1, 0}));
    V3 up = cross(right, f);
    float scale = 2.f * distance * std::tan(fov_y / 2) / float(std::max(1, viewport_height));
    for (int k = 0; k < 3; k++)
        target[std::size_t(k)] += (-dx * right[std::size_t(k)] + dy * up[std::size_t(k)]) * scale;
}

void OrbitCamera::zoom(float steps)
{
    distance = std::clamp(distance * std::pow(0.85f, steps), 0.02f, 500.f);
}

std::array<float, 3> OrbitCamera::eye() const
{
    // yaw 0, pitch 0: on +Z of the target, looking along -Z
    return {target[0] + distance * std::cos(pitch) * std::sin(yaw), target[1] + distance * std::sin(pitch),
            target[2] + distance * std::cos(pitch) * std::cos(yaw)};
}

Vec3 OrbitCamera::forward() const
{
    return norm(sub(target, eye()));
}

Ray OrbitCamera::ray(float x, float y, float width, float height) const
{
    V3 f = forward();
    V3 s = norm(cross(f, {0, 1, 0}));
    V3 u = cross(s, f);
    float t = std::tan(fov_y / 2), aspect = width / std::max(height, 1e-3f);
    float nx = (2.f * x / std::max(width, 1e-3f) - 1.f) * t * aspect, ny = (1.f - 2.f * y / std::max(height, 1e-3f)) * t;
    return {eye(), norm({f[0] + s[0] * nx + u[0] * ny, f[1] + s[1] * nx + u[1] * ny, f[2] + s[2] * nx + u[2] * ny})};
}

bool OrbitCamera::project(const Vec3 &p, float width, float height, std::array<float, 3> &out) const
{
    V3 e = eye(), f = forward();
    V3 s = norm(cross(f, {0, 1, 0}));
    V3 u = cross(s, f);
    V3 d = sub(p, e);
    float z = dot(d, f);
    if (z <= 1e-5f)
        return false;
    float t = std::tan(fov_y / 2), aspect = width / std::max(height, 1e-3f);
    float nx = dot(d, s) / (z * t * aspect), ny = dot(d, u) / (z * t);
    out = {(nx + 1.f) * 0.5f * width, (1.f - ny) * 0.5f * height, z};
    return true;
}

float OrbitCamera::world_per_unit(const Vec3 &p, float height) const
{
    float z = std::max(dot(sub(p, eye()), forward()), 1e-4f);
    return 2.f * z * std::tan(fov_y / 2) / std::max(height, 1.f);
}

Mat4 OrbitCamera::view() const
{
    V3 e = eye();
    V3 f = norm(sub(target, e));
    V3 s = norm(cross(f, {0, 1, 0}));
    V3 u = cross(s, f);
    return {s[0], u[0], -f[0], 0, s[1], u[1], -f[1], 0, s[2], u[2], -f[2], 0, -dot(s, e), -dot(u, e), dot(f, e), 1};
}

Mat4 OrbitCamera::projection(float aspect) const
{
    float n = std::max(0.005f, distance * 0.01f), fa = distance * 20.f + 10.f;
    float t = 1.f / std::tan(fov_y / 2);
    return {t / std::max(aspect, 1e-3f), 0, 0, 0, 0, t, 0, 0, 0, 0, (fa + n) / (n - fa), -1, 0, 0, 2 * fa * n / (n - fa), 0};
}

}  // namespace mc2vr::editor
