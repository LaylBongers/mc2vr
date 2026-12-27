// The viewport's transform gizmo for a hardpoint (docs/editor.md "Gizmo"): translate (3 axis arrows,
// 3 plane handles) or rotate (3 axis rings), in model axes or the hardpoint's local axes, a constant
// screen size. Hit testing, the drag math (a pointer position -> the hardpoint's offset / rotation)
// and the overlay geometry; no GL, no GTK. Screen coordinates are the widget's logical units, y down.
#pragma once

#include <array>
#include <vector>

#include "editor/model/camera.hpp"

namespace mc2vr::editor {

enum class GizmoMode { Translate, Rotate };
enum class GizmoSpace { Model, Local };
// An axis (X / Y / Z: arrow or ring) or a plane handle (named by the plane; index = its normal axis).
enum class GizmoPart { None, X, Y, Z, PlaneYZ, PlaneZX, PlaneXY };

using Vec3d = std::array<double, 3>;

// The hardpoint's rotation (XYZ Euler degrees, model axes: rotate about model X, then Y, then Z) of a
// rotation matrix (column vectors, R = Rz Ry Rx), the solution nearest `near` (each angle may wrap
// by 360; the two Euler solutions compared). At the gimbal edge (Y = +-90) X keeps near's value.
Vec3d euler_xyz_from(const std::array<Vec3d, 3> &rows, const Vec3d &near);
// The matrix (column vectors, rows[i][j] = R_ij) of an XYZ Euler rotation in degrees.
std::array<Vec3d, 3> euler_xyz_matrix(const Vec3d &deg);

class Gizmo {
public:
    static constexpr float SIZE = 90.f;          // arrow length / ring radius, screen units
    static constexpr float HIT = 8.f;            // hit distance, screen units
    static constexpr double SNAP_M = 0.01;       // Ctrl: 1 cm
    static constexpr double SNAP_DEG = 5.0;      // Ctrl: 5 degrees

    GizmoMode mode = GizmoMode::Translate;
    GizmoSpace space = GizmoSpace::Model;

    // Shows the gizmo at a hardpoint node (its model-space rest, row-vector 4x4: rows 0-2 its axes,
    // row 3 its origin); clear() hides it.
    void place(const std::array<double, 16> &rest);
    void clear() { placed_ = false; }
    bool placed() const { return placed_; }

    // The part under the screen point (None if none, or not placed).
    GizmoPart hit(const OrbitCamera &cam, float width, float height, float x, float y) const;
    // The overlay triangles (per vertex: xyz in model space, rgba) for the camera; `hover`
    // highlighted. While dragging only the dragged part is drawn.
    void geometry(const OrbitCamera &cam, float width, float height, GizmoPart hover, std::vector<float> &out) const;

    // A drag of `part` from the screen point (x, y), the hardpoint's values at the start. False (no
    // drag) if the part can't be dragged from this view (an axis pointing at the eye).
    bool begin(GizmoPart part, const OrbitCamera &cam, float width, float height, float x, float y,
               const Vec3d &offset, const Vec3d &rotation);
    bool dragging() const { return active_ != GizmoPart::None; }
    GizmoPart active() const { return active_; }
    // The hardpoint's values for the pointer at (x, y): offsets rounded to 0.1 mm, rotations to
    // 0.01 degrees; `snap`: translation to 1 cm (model axes: the values; local axes: the distance
    // moved), rotation by 5 degree steps.
    void drag(const OrbitCamera &cam, float width, float height, float x, float y, bool snap, Vec3d &offset,
              Vec3d &rotation);
    const Vec3d &start_offset() const { return offset0_; }
    const Vec3d &start_rotation() const { return rotation0_; }
    void end() { active_ = GizmoPart::None; }

private:
    std::array<Vec3d, 3> axes() const;   // the gizmo's axes (unit), in model space

    bool placed_ = false;
    Vec3d pivot_{0, 0, 0};
    std::array<Vec3d, 3> local_{};       // the hardpoint's axes (unit)
    // the drag
    GizmoPart active_ = GizmoPart::None;
    Vec3d pivot0_{}, offset0_{}, rotation0_{}, last_offset_{}, last_rotation_{};
    std::array<Vec3d, 3> axes0_{};
    double t0_ = 0;                       // axis drag: the start's parameter along the axis
    Vec3d hit0_{};                        // plane drag: the start's point on the plane
    float angle_ = 0, accum_ = 0;         // rotate drag: the pointer's last screen angle, the total
    std::array<float, 2> center_{};       // rotate drag: the pivot on screen
    double sign_ = 1;                     // rotate drag: screen angle -> rotation about the axis
};

}  // namespace mc2vr::editor
