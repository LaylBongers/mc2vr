// The alignment check — see body_align.hpp.

#include "vr/body_align.hpp"

#include <cmath>
#include <cstring>

#include "log.hpp"
#include "vr/camera_table.hpp"

namespace mc2vr::body_align {

namespace {

using math::conj;
using math::Quat;
using math::rotate;
using math::Vec3;

constexpr float kDeg = 57.29578f;

float clamp1(float c) { return c < -1.0f ? -1.0f : c > 1.0f ? 1.0f : c; }

float angle_deg(Quat a, Quat b)
{
    a = math::normalized(a);
    b = math::normalized(b);
    const float d = std::fabs(a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w);
    return 2.0f * std::acos(clamp1(d)) * kDeg;
}

float rotation_deg(Quat q) { return angle_deg(q, Quat{}); }

// The angle between q's up and +Y: how far q leaves gravity alignment.
float tilt_deg(Quat q) { return std::acos(clamp1(rotate(math::normalized(q), Vec3{0, 1, 0}).y)) * kDeg; }

// The angle between two 3x3 rotations given as rows (4x4 layout).
float rows_deg(const float *a, const float *b)
{
    float tr = 0.0f;
    for (int r = 0; r < 3; r++) tr += a[r * 4] * b[r * 4] + a[r * 4 + 1] * b[r * 4 + 1] + a[r * 4 + 2] * b[r * 4 + 2];
    return std::acos(clamp1(0.5f * (tr - 1.0f))) * kDeg;
}

struct Stat {
    float max = 0.0f, last = 0.0f;
    uint64_t n = 0;
    void add(float v)
    {
        last = v;
        max = n == 0 || v > max ? v : max;
        n++;
    }
};

struct Window {
    uint64_t solved = 0, evaluated = 0, unmatched = 0, turning = 0;
    // End to end.
    Stat eye_mm, view_deg, hand_mm[2];
    // Attribution.
    Stat local_tilt, head_mm, head_deg, rows, char_tilt, facing, moved_mm, turned_deg;
};
Window w;

Solved g_pending;  // the last solved frame, waiting for its camera and fill
struct View {
    uint64_t frame = 0;
    Vec3 t;
    Quat q;
    float rows[16];
};
View g_view;

void evaluate(const Solved &s)
{
    camera_table::PlayerFill f;
    if (g_view.frame != s.frame || !camera_table::last_player_fill(&f) || f.frame != s.frame) {
        w.unmatched++;
        return;
    }
    w.evaluated++;
    w.rows.add(rows_deg(f.pre, g_view.rows));
    w.moved_mm.add(math::distance(g_view.t, s.wt) * 1000.0f);
    w.turned_deg.add(angle_deg(g_view.q, s.wq));

    // The base turned between the solve's K (last frame's) and this view (a
    // snap or mouse turn): the body is a frame late by design; not counted.
    const float *b = g_view.rows;
    const Quat Kv = math::quat_from_basis(Vec3{-b[0], -b[1], -b[2]}, Vec3{b[4], b[5], b[6]}, Vec3{-b[8], -b[9], -b[10]});
    if (angle_deg(Kv, s.K) > 0.05f) {
        w.turning++;
        return;
    }

    // The rendered view: position, and its OpenXR view axes in the world
    // (rendered = (-row0, +row1, +row2), the measured signs, as K's).
    const float *r = f.out;
    const Vec3 C = math::load3(r + 12);
    const Vec3 R = {-r[0], -r[1], -r[2]}, U = {r[4], r[5], r[6]}, F = {r[8], r[9], r[10]};
    const Quat Qv = math::normalized(math::quat_from_basis(R, U, -F));

    const Vec3 eye_world = g_view.t + rotate(g_view.q, s.eye_model);
    w.eye_mm.add(math::distance(C, eye_world) * 1000.0f);
    w.view_deg.add(angle_deg(Qv, g_view.q * s.P * s.head_loc_rot));
    for (int side = 0; side < 2; side++) {
        if (!s.hand_ok[side]) continue;
        const Vec3 hand_world = g_view.t + rotate(g_view.q, s.hand_model[side]);
        const Vec3 seen = rotate(conj(Qv), hand_world - C);
        w.hand_mm[side].add(math::distance(seen, s.hand_expect[side]) * 1000.0f);
    }
}

}  // namespace

void on_solved(const Solved &s)
{
    if (g_pending.frame != 0 && g_pending.frame != s.frame) evaluate(g_pending);
    g_pending = s;
    w.solved++;

    w.local_tilt.add(tilt_deg(s.q_ls));
    w.head_mm.add(math::distance(s.head_union_pos, s.head_loc_pos) * 1000.0f);
    w.head_deg.add(angle_deg(s.head_union_rot, s.head_loc_rot));
    w.char_tilt.add(tilt_deg(s.wq));
    w.facing.add(rotation_deg(conj(s.K) * s.wq * s.P * conj(s.q_ls)));
}

void on_view(uint64_t frame, Vec3 char_pos, Quat char_rot, const float *rows)
{
    g_view.frame = frame;
    g_view.t = char_pos;
    g_view.q = math::normalized(char_rot);
    std::memcpy(g_view.rows, rows, sizeof g_view.rows);
}

void report_window()
{
    const Window win = w;
    w = Window{};
    if (win.solved == 0) return;
    const auto u = [](uint64_t v) { return (unsigned long long)v; };
    MC2VR_LOG("body: align | frames solved %llu evaluated %llu (base turning, skipped %llu) unmatched %llu | rendered view vs posed body: eye max %.1f "
              "last %.1f mm, view rotation max %.2f last %.2f deg, hand vs controller L max %.1f last %.1f mm (%llu) R "
              "max %.1f last %.1f mm (%llu) | why: LOCAL tilt vs STAGE max %.2f last %.2f deg, HMD via LOCAL vs STAGE "
              "head max %.1f last %.1f mm / max %.2f last %.2f deg, table rows vs body base max %.2f last %.2f deg, "
              "character tilt max %.2f last %.2f deg, facing residual max %.2f last %.2f deg, character moved solve -> "
              "camera max %.1f last %.1f mm / turned max %.2f last %.2f deg",
              u(win.solved), u(win.evaluated), u(win.turning), u(win.unmatched), win.eye_mm.max, win.eye_mm.last, win.view_deg.max,
              win.view_deg.last, win.hand_mm[0].max, win.hand_mm[0].last, u(win.hand_mm[0].n), win.hand_mm[1].max,
              win.hand_mm[1].last, u(win.hand_mm[1].n), win.local_tilt.max, win.local_tilt.last, win.head_mm.max,
              win.head_mm.last, win.head_deg.max, win.head_deg.last, win.rows.max, win.rows.last, win.char_tilt.max,
              win.char_tilt.last, win.facing.max, win.facing.last, win.moved_mm.max, win.moved_mm.last,
              win.turned_deg.max, win.turned_deg.last);
}

}  // namespace mc2vr::body_align
