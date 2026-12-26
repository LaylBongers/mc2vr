// The viewport's orbit camera (docs/editor.md): yaw / pitch / distance around a target point, in
// model space (Y up). Matrices are column-major 4x4 for OpenGL. No GL, no GTK.
#pragma once

#include <array>

namespace mc2vr::editor {

using Mat4 = std::array<float, 16>;   // column-major
using Vec3 = std::array<float, 3>;

// A ray in model space: origin + t * dir (dir unit).
struct Ray {
    Vec3 origin{0, 0, 0};
    Vec3 dir{0, 0, -1};
};

Mat4 mat4_mul(const Mat4 &a, const Mat4 &b);
// p' = m * (p, w)
std::array<float, 3> mat4_apply(const Mat4 &m, const std::array<float, 3> &p, float w = 1.f);

struct OrbitCamera {
    float yaw = 0.6f;          // radians about +Y; 0 looks along -Z (from the model's front, +Z)
    float pitch = 0.25f;       // radians, up positive
    float distance = 3.f;
    std::array<float, 3> target{0, 1, 0};
    float fov_y = 0.8f;        // radians

    // Frames a bounding box (min xyz, max xyz).
    void frame(const std::array<double, 6> &bbox);
    // Drag deltas in pixels.
    void orbit(float dx, float dy);
    void pan(float dx, float dy, int viewport_height);
    void zoom(float steps);    // > 0: closer

    std::array<float, 3> eye() const;
    Vec3 forward() const;      // unit, eye -> target

    // Screen <-> model space, for a width x height viewport in any unit (the widget's logical
    // pixels), y down. The ray through the screen point (from the eye).
    Ray ray(float x, float y, float width, float height) const;
    // The screen point of p (x, y) and its depth along the view; false if p isn't in front.
    bool project(const Vec3 &p, float width, float height, std::array<float, 3> &out) const;
    // Model-space length of one screen unit at p's depth (a constant-screen-size overlay).
    float world_per_unit(const Vec3 &p, float height) const;

    Mat4 view() const;
    Mat4 projection(float aspect) const;
    Mat4 view_projection(float aspect) const { return mat4_mul(projection(aspect), view()); }
};

}  // namespace mc2vr::editor
