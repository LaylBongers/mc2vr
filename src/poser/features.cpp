// Feature builder — see features.hpp.

#include "poser/features.hpp"

#include <cmath>

#include <algorithm>

namespace mc2vr::poser {

namespace {

namespace shm = poser_shm;

constexpr double kSampleDt = 1.0 / 60.0;  // the sample grid (egoposer.md)

M3 yaw_of(const M3 &R)
{
    const V3 f = R * V3{0, 0, -1};
    return rot_y(std::atan2(-f.x, -f.z));
}

void put6d(double *dst, const M3 &R)
{
    for (int c = 0; c < 2; c++)
        for (int r = 0; r < 3; r++) dst[3 * c + r] = R.m[r][c];
}

void put3(double *dst, V3 v) { dst[0] = v.x, dst[1] = v.y, dst[2] = v.z; }

} // namespace

// Rotation between a and b: the lerped matrix, orthonormalized (Gram-Schmidt).
static M3 blend_rot(const M3 &a, const M3 &b, double t)
{
    const V3 c0 = normalized(a.col(0) * (1 - t) + b.col(0) * t);
    V3 c1 = a.col(1) * (1 - t) + b.col(1) * t;
    c1 = normalized(c1 - c0 * dot(c1, c0));
    return M3::from_cols(c0, c1, cross(c0, c1));
}

double scale_for(const Rest &rest, double player_eye_height)
{
    return player_eye_height > 0 ? rest.eye_height / player_eye_height : 1.0;
}

void Builder::push(const shm::Sample &s)
{
    Frame &f = hist_[head_];
    f.gap = (s.flags & shm::kSampleGap) != 0 || !have_prev_ || s.grid != prev_grid_ + 1;
    have_prev_ = true;
    prev_grid_ = s.grid;
    f.time = s.time;
    f.grid = s.grid;
    f.flags = 0;
    static constexpr uint32_t kHeld[3] = {shm::kBodyHeadHeld, shm::kBodyLeftHeld, shm::kBodyRightHeld};
    static constexpr uint32_t kRest[2] = {shm::kBodyLeftRest, shm::kBodyRightRest};
    static constexpr uint32_t kSlot[3] = {shm::kHead, shm::kGripLeft, shm::kGripRight};
    bool valid[3];
    for (int j = 0; j < 3; j++) {
        const shm::Pose &p = s.pose[kSlot[j]];
        valid[j] = (p.flags & shm::kPoseValid) == shm::kPoseValid;
        if (valid[j]) {
            last_pos_[j] = {p.pos[0], p.pos[1], p.pos[2]};
            last_rot_[j] = quat_to_mat(p.rot);
            have_last_[j] = true;
        }
    }
    // The head: its pose, held while invalid (the runtime and compositor own
    // head-tracking loss); a head never valid yet stands at a rest height.
    if (have_last_[0]) {
        f.pos[0] = last_pos_[0];
        f.rot[0] = last_rot_[0];
    } else {
        f.pos[0] = {0, kRestHeadHeight, 0};
        f.rot[0] = M3{};
    }
    if (!valid[0]) f.flags |= kHeld[0];
    // The hands relax toward the rest pose beside the hip while their grip is
    // invalid (from the last valid pose), and return when it's back.
    const M3 ry = yaw_of(f.rot[0]);
    for (int h = 0; h < 2; h++) {
        const int j = 1 + h;
        relax_[h] = valid[j] ? std::max(0.0, relax_[h] - kSampleDt / shm::kHandReturnS)
                             : std::min(1.0, relax_[h] + kSampleDt / shm::kHandRelaxS);
        const V3 rest_pos = f.pos[0] + ry * kRestHand[h];
        if (have_last_[j]) {
            f.pos[j] = last_pos_[j] * (1 - relax_[h]) + rest_pos * relax_[h];
            f.rot[j] = blend_rot(last_rot_[j], ry, relax_[h]);
        } else {
            f.pos[j] = rest_pos;
            f.rot[j] = ry;
        }
        if (!valid[j]) f.flags |= kHeld[j];
        if (relax_[h] >= 1) f.flags |= kRest[h];
        f.hand_tracked[h] = 1 - relax_[h];
    }
    head_ = (head_ + 1) % kHistory;
    if (count_ < kHistory) count_++;
}

void Builder::build(const Rest &rest, double player_eye_height, Window &out) const
{
    const int L = count_;
    int rs = -1;  // the newest run's first frame (history index), -1 = before the history
    for (int i = L - 1; i >= 0; i--)
        if (at(i).gap) {
            rs = i;
            break;
        }
    int start = L - kWindow;
    if (start < rs) start = rs;
    if (start < 0) start = 0;
    const int m = L - start, pad = kWindow - m;
    const double s = scale_for(rest, player_eye_height);

    struct Conv {
        M3 r[3];
        V3 p[3];
    };
    auto conv = [&](const Frame &f) {
        Conv c;
        c.r[0] = kStageToAmass * f.rot[0] * kViewToHead;
        c.r[1] = kStageToAmass * f.rot[1] * rest.grip_rot[0];
        c.r[2] = kStageToAmass * f.rot[2] * rest.grip_rot[1];
        c.p[0] = kStageToAmass * f.pos[0] * s + c.r[0] * rest.o_head;
        c.p[1] = kStageToAmass * f.pos[1] * s + c.r[1] * rest.grip_offset[0];
        c.p[2] = kStageToAmass * f.pos[2] * s + c.r[2] * rest.grip_offset[1];
        return c;
    };

    // Converted frames from start - 1 (frame 0's predecessor, if in the run) to L - 1.
    Conv cv[kWindow + 1];
    const int base = start > 0 ? start - 1 : 0;
    for (int i = base; i < L; i++) cv[i - base] = conv(at(i));

    double raw[kWindow][54];
    for (int t = 0; t < kWindow; t++) {
        const int e = t < pad ? start : start + (t - pad);
        const Conv &c = cv[e - base];
        const bool has_pred = t >= pad && e > rs && e >= 1;
        const Conv *pc = has_pred ? &cv[e - 1 - base] : nullptr;
        for (int j = 0; j < 3; j++) {
            put6d(&raw[t][6 * j], c.r[j]);
            put6d(&raw[t][18 + 6 * j], has_pred ? transpose(pc->r[j]) * c.r[j] : M3{});
            put3(&raw[t][36 + 3 * j], c.p[j]);
            put3(&raw[t][45 + 3 * j], has_pred ? c.p[j] - pc->p[j] : V3{});
        }
    }

    // AvatarNet.forward steps 1-2: horizontal positions relative to the
    // frame's head, then the xy deltas against window frame 0 (head, L, R).
    for (int t = 0; t < kWindow; t++) {
        const double hx = raw[t][36], hy = raw[t][37];
        for (int o : {36, 39, 42}) raw[t][o] -= hx, raw[t][o + 1] -= hy;
    }
    for (int t = 0; t < kWindow; t++) {
        float *f = &out.feat[t * 60];
        for (int i = 0; i < 54; i++) f[i] = (float)raw[t][i];
        for (int j = 0; j < 3; j++) {
            const int o = 36 + 3 * j;
            f[54 + 2 * j] = (float)(raw[t][o] - raw[0][o]);
            f[55 + 2 * j] = (float)(raw[t][o + 1] - raw[0][o + 1]);
        }
    }
    out.head_joint = cv[L - 1 - base].p[0];
    out.wrist[0] = cv[L - 1 - base].p[1];
    out.wrist[1] = cv[L - 1 - base].p[2];
    out.scale = s;
    out.flags = at(L - 1).flags | (pad > 0 ? shm::kBodyWindowPadded : 0);
    out.hand_tracked[0] = at(L - 1).hand_tracked[0];
    out.hand_tracked[1] = at(L - 1).hand_tracked[1];
    out.frames = (uint32_t)m;
    out.time = at(L - 1).time;
    out.grid = at(L - 1).grid;
}

} // namespace mc2vr::poser
