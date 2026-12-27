#include "editor/model/gizmo.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

#include "editor/model/pick.hpp"

namespace mc2vr::editor {

namespace {

constexpr double PI = 3.14159265358979323846;
constexpr double DEG = PI / 180.0;

Vec3d add(Vec3d a, Vec3d b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
Vec3d sub(Vec3d a, Vec3d b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
Vec3d mul(Vec3d a, double s) { return {a[0] * s, a[1] * s, a[2] * s}; }
double dot(Vec3d a, Vec3d b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
Vec3d cross(Vec3d a, Vec3d b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }
Vec3d norm(Vec3d a)
{
    double l = std::sqrt(dot(a, a));
    return l > 0 ? mul(a, 1.0 / l) : a;
}
Vec3d d3(const Vec3 &v) { return {v[0], v[1], v[2]}; }
Vec3 f3(const Vec3d &v) { return {float(v[0]), float(v[1]), float(v[2])}; }
double round_to(double v, double step)
{
    double r = std::round(v / step) * step;
    return r == 0.0 ? 0.0 : r;   // no -0
}

using Rgba = std::array<float, 4>;
const Rgba AXIS_COLOUR[3] = {{0.93f, 0.27f, 0.31f, 1}, {0.47f, 0.80f, 0.22f, 1}, {0.27f, 0.52f, 0.96f, 1}};
const Rgba HOT = {1.f, 0.85f, 0.25f, 1};

int axis_of(GizmoPart p)
{
    switch (p) {
    case GizmoPart::X: case GizmoPart::PlaneYZ: return 0;
    case GizmoPart::Y: case GizmoPart::PlaneZX: return 1;
    case GizmoPart::Z: case GizmoPart::PlaneXY: return 2;
    default: return -1;
    }
}
bool is_plane(GizmoPart p) { return p == GizmoPart::PlaneYZ || p == GizmoPart::PlaneZX || p == GizmoPart::PlaneXY; }
GizmoPart axis_part(int k) { return GizmoPart(int(GizmoPart::X) + k); }
GizmoPart plane_part(int k) { return GizmoPart(int(GizmoPart::PlaneYZ) + k); }

// visibility: an arrow pointing at the eye can't be dragged; a plane seen edge-on neither
bool arrow_visible(const Vec3d &axis, const Vec3d &view) { return std::abs(dot(axis, view)) < 0.97; }
bool plane_visible(const Vec3d &normal, const Vec3d &view) { return std::abs(dot(normal, view)) > 0.25; }

// plane handle corners (fractions of the size along the plane's two axes)
constexpr double PLANE_IN = 0.28, PLANE_OUT = 0.48;
constexpr int RING_SEGMENTS = 64;

struct Tris {
    std::vector<float> &out;
    Vec3d eye;
    void vert(const Vec3d &p, const Rgba &c)
    {
        out.insert(out.end(), {float(p[0]), float(p[1]), float(p[2]), c[0], c[1], c[2], c[3]});
    }
    void tri(const Vec3d &a, const Vec3d &b, const Vec3d &c, const Rgba &col)
    {
        vert(a, col);
        vert(b, col);
        vert(c, col);
    }
    void quad(const Vec3d &a, const Vec3d &b, const Vec3d &c, const Vec3d &d, const Rgba &col)
    {
        tri(a, b, c, col);
        tri(a, c, d, col);
    }
    // a camera-facing band from p to q, `width` wide (model units)
    void ribbon(const Vec3d &p, const Vec3d &q, double width, const Rgba &col)
    {
        Vec3d mid = mul(add(p, q), 0.5);
        Vec3d side = mul(norm(cross(sub(q, p), sub(eye, mid))), width / 2);
        quad(sub(p, side), add(p, side), add(q, side), sub(q, side), col);
    }
    void cone(const Vec3d &base, const Vec3d &tip, double radius, const Rgba &col)
    {
        Vec3d ax = norm(sub(tip, base));
        Vec3d u = norm(cross(ax, std::abs(ax[1]) < 0.9 ? Vec3d{0, 1, 0} : Vec3d{1, 0, 0}));
        Vec3d w = cross(ax, u);
        constexpr int N = 14;
        for (int i = 0; i < N; i++) {
            double a0 = 2 * PI * i / N, a1 = 2 * PI * (i + 1) / N;
            Vec3d p0 = add(base, add(mul(u, radius * std::cos(a0)), mul(w, radius * std::sin(a0))));
            Vec3d p1 = add(base, add(mul(u, radius * std::cos(a1)), mul(w, radius * std::sin(a1))));
            Rgba shade = col;   // a cheap side shading so the cone reads as 3D
            float k = float(0.75 + 0.25 * std::cos(a0 + a1));
            for (int c = 0; c < 3; c++)
                shade[std::size_t(c)] *= k;
            tri(p0, p1, tip, shade);
            tri(p1, p0, base, col);
        }
    }
};

}  // namespace

std::array<Vec3d, 3> euler_xyz_matrix(const Vec3d &deg)
{
    double cx = std::cos(deg[0] * DEG), sx = std::sin(deg[0] * DEG);
    double cy = std::cos(deg[1] * DEG), sy = std::sin(deg[1] * DEG);
    double cz = std::cos(deg[2] * DEG), sz = std::sin(deg[2] * DEG);
    // R = Rz Ry Rx (column vectors): about X first, then Y, then Z, all model axes
    return {{{cy * cz, cz * sy * sx - sz * cx, cz * sy * cx + sz * sx},
             {cy * sz, sz * sy * sx + cz * cx, sz * sy * cx - cz * sx},
             {-sy, cy * sx, cy * cx}}};
}

Vec3d euler_xyz_from(const std::array<Vec3d, 3> &r, const Vec3d &near)
{
    std::vector<Vec3d> cands;   // radians
    double cy = std::hypot(r[0][0], r[1][0]);
    if (cy > 1e-5) {
        double x = std::atan2(r[2][1], r[2][2]), y = std::atan2(-r[2][0], cy), z = std::atan2(r[1][0], r[0][0]);
        cands.push_back({x, y, z});
        cands.push_back({x + PI, PI - y, z + PI});
    } else {
        // gimbal edge: only x - z (Y = +90) or x + z (Y = -90) is defined; X keeps its value
        double x = near[0] * DEG;
        if (r[2][0] < 0)
            cands.push_back({x, PI / 2, x - std::atan2(r[0][1], r[0][2])});
        else
            cands.push_back({x, -PI / 2, std::atan2(-r[0][1], -r[0][2]) - x});
    }
    Vec3d best{};
    double best_cost = std::numeric_limits<double>::max();
    for (const Vec3d &c : cands) {
        Vec3d e;
        double cost = 0;
        for (std::size_t k = 0; k < 3; k++) {
            double a = c[k] / DEG;
            a += 360.0 * std::round((near[k] - a) / 360.0);
            e[k] = a;
            cost += std::abs(a - near[k]);
        }
        if (cost < best_cost) {
            best_cost = cost;
            best = e;
        }
    }
    return best;
}

void Gizmo::place(const std::array<double, 16> &rest)
{
    placed_ = true;
    pivot_ = {rest[12], rest[13], rest[14]};
    for (std::size_t a = 0; a < 3; a++)
        local_[a] = norm({rest[4 * a], rest[4 * a + 1], rest[4 * a + 2]});
}

std::array<Vec3d, 3> Gizmo::axes() const
{
    if (space == GizmoSpace::Local)
        return local_;
    return {{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}};
}

GizmoPart Gizmo::hit(const OrbitCamera &cam, float width, float height, float x, float y) const
{
    if (!placed_)
        return GizmoPart::None;
    auto ax = axes();
    Vec3d eye = d3(cam.eye()), view = norm(sub(pivot_, eye));
    double size = SIZE * cam.world_per_unit(f3(pivot_), height);
    auto screen = [&](const Vec3d &p, std::array<float, 3> &s) { return cam.project(f3(p), width, height, s); };
    GizmoPart best = GizmoPart::None;
    float best_d = HIT;
    if (mode == GizmoMode::Translate) {
        // plane handles first (drawn over the arrows): inside the projected square
        for (int k = 0; k < 3; k++) {
            if (!plane_visible(ax[std::size_t(k)], view))
                continue;
            const Vec3d &a = ax[std::size_t((k + 1) % 3)], &b = ax[std::size_t((k + 2) % 3)];
            double lo = PLANE_IN * size, hi = PLANE_OUT * size;
            Vec3d c[4] = {add(pivot_, add(mul(a, lo), mul(b, lo))), add(pivot_, add(mul(a, hi), mul(b, lo))),
                          add(pivot_, add(mul(a, hi), mul(b, hi))), add(pivot_, add(mul(a, lo), mul(b, hi)))};
            std::array<float, 3> s[4];
            bool ok = true;
            for (int i = 0; i < 4; i++)
                ok = ok && screen(c[i], s[i]);
            if (!ok)
                continue;
            int pos = 0, neg = 0;
            for (int i = 0; i < 4; i++) {
                const auto &p = s[i], &q = s[(i + 1) % 4];
                float cr = (q[0] - p[0]) * (y - p[1]) - (q[1] - p[1]) * (x - p[0]);
                (cr >= 0 ? pos : neg)++;
            }
            if (pos == 0 || neg == 0)
                return plane_part(k);
        }
        std::array<float, 3> so;
        if (!screen(pivot_, so))
            return GizmoPart::None;
        for (int k = 0; k < 3; k++) {
            if (!arrow_visible(ax[std::size_t(k)], view))
                continue;
            std::array<float, 3> st;
            if (!screen(add(pivot_, mul(ax[std::size_t(k)], size)), st))
                continue;
            float d = segment_distance(x, y, so[0], so[1], st[0], st[1]);
            if (d < best_d) {
                best_d = d;
                best = axis_part(k);
            }
        }
        return best;
    }
    for (int k = 0; k < 3; k++) {
        const Vec3d &a = ax[std::size_t((k + 1) % 3)], &b = ax[std::size_t((k + 2) % 3)];
        std::array<float, 3> prev{};
        bool prev_ok = false;
        for (int i = 0; i <= RING_SEGMENTS; i++) {
            double t = 2 * PI * i / RING_SEGMENTS;
            Vec3d rel = add(mul(a, size * std::cos(t)), mul(b, size * std::sin(t)));
            std::array<float, 3> s;
            bool ok = screen(add(pivot_, rel), s);
            if (ok && prev_ok) {
                // the far half of a ring is behind the near halves of the others
                float d = segment_distance(x, y, prev[0], prev[1], s[0], s[1]) + (dot(rel, view) > 0 ? 3.f : 0.f);
                if (d < best_d) {
                    best_d = d;
                    best = axis_part(k);
                }
            }
            prev = s;
            prev_ok = ok;
        }
    }
    return best;
}

void Gizmo::geometry(const OrbitCamera &cam, float width, float height, GizmoPart hover, std::vector<float> &out) const
{
    (void)width;
    if (!placed_)
        return;
    auto ax = axes();
    Vec3d eye = d3(cam.eye()), view = norm(sub(pivot_, eye));
    double unit = cam.world_per_unit(f3(pivot_), height), size = SIZE * unit;
    Tris t{out, eye};
    auto shown = [&](GizmoPart p) { return active_ == GizmoPart::None || active_ == p; };
    auto colour = [&](GizmoPart p, int k) { return p == hover || p == active_ ? HOT : AXIS_COLOUR[k]; };
    if (mode == GizmoMode::Translate) {
        for (int k = 0; k < 3; k++) {
            GizmoPart p = axis_part(k);
            if (!shown(p) || !arrow_visible(ax[std::size_t(k)], view))
                continue;
            Rgba c = colour(p, k);
            Vec3d a = ax[std::size_t(k)];
            t.ribbon(pivot_, add(pivot_, mul(a, 0.8 * size)), (p == hover ? 4.5 : 3.0) * unit, c);
            t.cone(add(pivot_, mul(a, 0.78 * size)), add(pivot_, mul(a, size)), 0.07 * size, c);
        }
        for (int k = 0; k < 3; k++) {
            GizmoPart p = plane_part(k);
            if (!shown(p) || !plane_visible(ax[std::size_t(k)], view))
                continue;
            Rgba c = colour(p, k);
            c[3] = p == hover || p == active_ ? 0.75f : 0.45f;
            const Vec3d &a = ax[std::size_t((k + 1) % 3)], &b = ax[std::size_t((k + 2) % 3)];
            double lo = PLANE_IN * size, hi = PLANE_OUT * size;
            t.quad(add(pivot_, add(mul(a, lo), mul(b, lo))), add(pivot_, add(mul(a, hi), mul(b, lo))),
                   add(pivot_, add(mul(a, hi), mul(b, hi))), add(pivot_, add(mul(a, lo), mul(b, hi))), c);
        }
        return;
    }
    for (int k = 0; k < 3; k++) {
        GizmoPart p = axis_part(k);
        if (!shown(p))
            continue;
        Rgba c = colour(p, k);
        double w = (p == hover || p == active_ ? 4.5 : 3.0) * unit;
        const Vec3d &a = ax[std::size_t((k + 1) % 3)], &b = ax[std::size_t((k + 2) % 3)];
        for (int i = 0; i < RING_SEGMENTS; i++) {
            double t0 = 2 * PI * i / RING_SEGMENTS, t1 = 2 * PI * (i + 1) / RING_SEGMENTS;
            Vec3d r0 = add(mul(a, size * std::cos(t0)), mul(b, size * std::sin(t0)));
            Vec3d r1 = add(mul(a, size * std::cos(t1)), mul(b, size * std::sin(t1)));
            Rgba seg = c;
            if (dot(add(r0, r1), view) > 0)   // the far half, dimmed
                seg[3] = 0.3f;
            t.ribbon(add(pivot_, r0), add(pivot_, r1), w, seg);
        }
    }
}

bool Gizmo::begin(GizmoPart part, const OrbitCamera &cam, float width, float height, float x, float y,
                  const Vec3d &offset, const Vec3d &rotation)
{
    int k = axis_of(part);
    if (!placed_ || k < 0)
        return false;
    axes0_ = axes();
    pivot0_ = pivot_;
    offset0_ = last_offset_ = offset;
    rotation0_ = last_rotation_ = rotation;
    Ray ray = cam.ray(x, y, width, height);
    Vec3d o = d3(ray.origin), d = d3(ray.dir);
    const Vec3d &a = axes0_[std::size_t(k)];
    if (mode == GizmoMode::Rotate) {
        std::array<float, 3> c;
        if (!cam.project(f3(pivot0_), width, height, c))
            return false;
        center_ = {c[0], c[1]};
        angle_ = std::atan2(y - c[1], x - c[0]);
        accum_ = 0;
        sign_ = dot(a, sub(d3(cam.eye()), pivot0_)) > 0 ? -1.0 : 1.0;
    } else if (is_plane(part)) {
        double den = dot(a, d);
        if (std::abs(den) < 1e-4)
            return false;
        double s = dot(sub(pivot0_, o), a) / den;
        if (s <= 0)
            return false;
        hit0_ = add(o, mul(d, s));
    } else {
        double b = dot(a, d), den = 1 - b * b;
        if (den < 1e-4)
            return false;
        Vec3d w0 = sub(pivot0_, o);
        t0_ = (b * dot(d, w0) - dot(a, w0)) / den;
    }
    active_ = part;
    return true;
}

void Gizmo::drag(const OrbitCamera &cam, float width, float height, float x, float y, bool snap, Vec3d &offset,
                 Vec3d &rotation)
{
    offset = last_offset_;
    rotation = last_rotation_;
    int k = axis_of(active_);
    if (k < 0)
        return;
    Ray ray = cam.ray(x, y, width, height);
    Vec3d o = d3(ray.origin), d = d3(ray.dir);
    const Vec3d &a = axes0_[std::size_t(k)];
    if (mode == GizmoMode::Rotate) {
        float ang = std::atan2(y - center_[1], x - center_[0]);
        float step = ang - angle_;
        while (step > float(PI))
            step -= float(2 * PI);
        while (step < -float(PI))
            step += float(2 * PI);
        accum_ += step;
        angle_ = ang;
        double theta = sign_ * double(accum_);
        if (snap)
            theta = round_to(theta, SNAP_DEG * DEG);
        // R = Rot(axis, theta) R0: about a model axis, or the hardpoint's own (R0's column)
        double c = std::cos(theta), s = std::sin(theta), v = 1 - c;
        std::array<Vec3d, 3> rot = {{{c + a[0] * a[0] * v, a[0] * a[1] * v - a[2] * s, a[0] * a[2] * v + a[1] * s},
                                     {a[1] * a[0] * v + a[2] * s, c + a[1] * a[1] * v, a[1] * a[2] * v - a[0] * s},
                                     {a[2] * a[0] * v - a[1] * s, a[2] * a[1] * v + a[0] * s, c + a[2] * a[2] * v}}};
        std::array<Vec3d, 3> r0 = euler_xyz_matrix(rotation0_), r{};
        for (std::size_t i = 0; i < 3; i++)
            for (std::size_t j = 0; j < 3; j++)
                r[i][j] = rot[i][0] * r0[0][j] + rot[i][1] * r0[1][j] + rot[i][2] * r0[2][j];
        Vec3d e = euler_xyz_from(r, last_rotation_);
        last_rotation_ = e;   // continuity: the next solution nearest this one
        for (std::size_t i = 0; i < 3; i++)
            rotation[i] = std::abs(e[i] - rotation0_[i]) < 1e-6 ? rotation0_[i] : round_to(e[i], 0.01);
        return;
    }
    // translate: the distance moved along each dragged axis
    std::array<double, 3> comp{0, 0, 0};
    std::array<bool, 3> used{false, false, false};
    if (is_plane(active_)) {
        double den = dot(a, d);
        if (std::abs(den) < 1e-4)
            return;
        double s = dot(sub(pivot0_, o), a) / den;
        if (s <= 0)
            return;
        Vec3d delta = sub(add(o, mul(d, s)), hit0_);
        for (int i : {(k + 1) % 3, (k + 2) % 3}) {
            comp[std::size_t(i)] = dot(delta, axes0_[std::size_t(i)]);
            used[std::size_t(i)] = true;
        }
    } else {
        double b = dot(a, d), den = 1 - b * b;
        if (den < 1e-4)
            return;
        Vec3d w0 = sub(pivot0_, o);
        comp[std::size_t(k)] = (b * dot(d, w0) - dot(a, w0)) / den - t0_;
        used[std::size_t(k)] = true;
    }
    bool local = space == GizmoSpace::Local;
    if (snap && local)
        for (double &c : comp)
            c = round_to(c, SNAP_M);
    Vec3d off = offset0_;
    for (std::size_t i = 0; i < 3; i++)
        off = add(off, mul(axes0_[i], comp[i]));
    for (std::size_t i = 0; i < 3; i++) {
        if (snap && !local && used[i])
            off[i] = round_to(off[i], SNAP_M);
        // only what moved is rounded (an untouched value keeps its authored digits)
        offset[i] = std::abs(off[i] - offset0_[i]) < 1e-9 ? offset0_[i] : round_to(off[i], 1e-4);
    }
    last_offset_ = offset;
}

}  // namespace mc2vr::editor
