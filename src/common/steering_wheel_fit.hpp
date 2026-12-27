// The steering wheel fitted to a driver's palms (docs/vehicle_first_person.md "Generated
// placements"): the asset library fits it offline from the seat's idle clip (mc2vr_packager
// fit-seats); the carrier only shares the radius family's constants. Header-only, no project
// dependencies; templated on the scalar.
//
// Seat space = the rider's model space: +X the character's left, +Y up, +Z forward. From the two
// palm helpers in the centre steer pose (the animators put both on the rim): centre = their
// midpoint, radius = half their distance (sane in kMinRadius..kMaxRadius), the column axis back
// toward the driver (seat -Z) raised by the tilt, square to the line between the palms. The wheel
// model's +X / +Y / +Z map to right / up / normal (docs/mod_assets.md "Steering wheel family").
#pragma once

#include <cmath>
#include <cstdint>

namespace mc2vr::wheel_fit {

// The fit's sanity range for the radius (m).
constexpr double kMinRadius = 0.10, kMaxRadius = 0.30;
// The column's default angle above horizontal, toward the driver (fit-seats --tilt).
constexpr double kDefaultTiltDeg = 25.0;
// The wheel models mc2vr_steering_wheel_r<n>: rim radius n cm.
constexpr int kMinCm = 14, kMaxCm = 26;

template <class T>
struct V3 {
    T x = 0, y = 0, z = 0;
};

template <class T>
struct Wheel {
    V3<T> centre;
    V3<T> right, up, normal;  // the wheel plane's axes; normal toward the driver
    T radius = 0;
};

// The model variant for a fitted radius: the nearest whole cm, clamped to the family.
template <class T>
int radius_cm(T radius)
{
    long n = std::lround(radius * T(100));
    return n < kMinCm ? kMinCm : n > kMaxCm ? kMaxCm : int(n);
}

// palm[0] the left palm helper, palm[1] the right, seat space; tilt in radians. False (out
// partly filled: centre and radius) for a radius outside the sanity range or a degenerate pose.
template <class T>
bool fit(const V3<T> palm[2], T tilt, Wheel<T> *out)
{
    auto sub = [](V3<T> a, V3<T> b) { return V3<T>{a.x - b.x, a.y - b.y, a.z - b.z}; };
    auto scale = [](V3<T> a, T s) { return V3<T>{a.x * s, a.y * s, a.z * s}; };
    auto dot = [](V3<T> a, V3<T> b) { return a.x * b.x + a.y * b.y + a.z * b.z; };
    auto normalize = [&](V3<T> a, V3<T> *n) {
        T len = std::sqrt(dot(a, a));
        if (!(len > T(1e-10))) return false;
        *n = scale(a, T(1) / len);
        return true;
    };
    // model +X is the character's left, so left -> right runs to the driver's right
    const V3<T> across = sub(palm[1], palm[0]);
    Wheel<T> w;
    w.centre = scale(V3<T>{palm[0].x + palm[1].x, palm[0].y + palm[1].y, palm[0].z + palm[1].z}, T(0.5));
    w.radius = T(0.5) * std::sqrt(dot(across, across));
    bool ok = w.radius >= T(kMinRadius) && w.radius <= T(kMaxRadius) && normalize(across, &w.right);
    // The column: from the wheel back toward the driver (seat -Z), raised by the tilt, square to
    // the line between the palms. (Aimed at the chest it pitched the wrong way: the chest bone
    // sits below the wheel's centre in the seat poses, live 2026-12-24.)
    const V3<T> column = {T(0), std::sin(tilt), -std::cos(tilt)};
    ok = ok && normalize(sub(column, scale(w.right, dot(column, w.right))), &w.normal);
    if (ok)
        w.up = {w.normal.y * w.right.z - w.normal.z * w.right.y, w.normal.z * w.right.x - w.normal.x * w.right.z,
                w.normal.x * w.right.y - w.normal.y * w.right.x};
    *out = w;
    return ok;
}

}  // namespace mc2vr::wheel_fit
