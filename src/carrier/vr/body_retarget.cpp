// Retargeting the EgoPoser body onto the game skeleton — see body_retarget.hpp.

#include "vr/body_retarget.hpp"

#include <cmath>

namespace mc2vr::body_retarget {

using math::conj;
using math::cross;
using math::dot;
using math::length;
using math::normalize;
using math::normalized;
using math::reject;
using math::rotate;

namespace {

constexpr float kPi = 3.14159265358979f;

// The joint whose direction from joint j is j's rest segment (-1: none, the
// alignment is identity; -2: the wrist, see init()).
constexpr int kAlignChild[kJoints] = {
    -1,      // pelvis: SMPL rest = upright facing +Z; the game Root's reference rotation is identity too
    4, 5,    // hips -> knees
    6,       // spine1 -> spine2
    7, 8,    // knees -> ankles
    9,       // spine2 -> spine3
    10, 11,  // ankles -> feet
    12,      // spine3 -> neck
    -1, -1,  // feet (toes): no child joint
    15,      // neck -> head
    16, 17,  // collars -> shoulders
    -1,      // head: no child joint (the HMD drives it)
    18, 19,  // shoulders -> elbows
    20, 21,  // elbows -> wrists
    -2, -2,  // wrists: game hand -> middle finger base against SMPL's forearm line
};

// Orthonormal frame (d, ref ⟂ d, d × ref⟂) as a rotation.
Quat dir_frame(Vec3 d, Vec3 ref)
{
    Vec3 x, y;
    normalize(d, &x);
    if (!normalize(reject(ref, x), &y, 1e-4f)) return Quat{};
    return math::quat_from_basis(x, y, cross(x, y));
}

// The rotation taking segment direction `from` onto `to` while keeping the
// twist reference (model +Z, the facing; +Y if a segment runs nearly along
// +Z) on the same side: front stays front, so no spurious twist.
Quat align_dirs(Vec3 from, Vec3 to)
{
    Vec3 uf, ut;
    if (!normalize(from, &uf) || !normalize(to, &ut)) return Quat{};
    Vec3 ref = {0, 0, 1};
    if (std::fabs(uf.z) > 0.9f || std::fabs(ut.z) > 0.9f) ref = {0, 1, 0};
    return normalized(dir_frame(ut, ref) * conj(dir_frame(uf, ref)));
}

float angle_deg(Quat q)
{
    const float w = std::fmin(1.0f, std::fabs(q.w));
    return 2.0f * std::acos(w) * 180.0f / kPi;
}

bool descends(const Rig &rig, int b, int ancestor)
{
    while (b > ancestor) b = rig.parent[b];
    return b == ancestor;
}

} // namespace

Quat grip_to_wrist(int side)
{
    // kGripToWrist (rows): L (0,-1,0 / -1,0,0 / 0,0,-1), R (0,1,0 / 1,0,0 / 0,0,-1).
    const float s = side == 0 ? -1.0f : 1.0f;
    return math::quat_from_basis({0, s, 0}, {s, 0, 0}, {0, 0, -1});
}

Vec3 grip_to_wrist_offset(int side) { return {side == 0 ? -0.08f : 0.08f, 0.0f, 0.0f}; }

Quat view_to_head(Quat view) { return normalized(view * Quat{0, 1, 0, 0}); }

Quat yaw_of(Quat q)
{
    const Vec3 f = rotate(q, Vec3{0, 0, 1});
    if (f.x * f.x + f.z * f.z < 1e-8f) return Quat{};
    return math::quat_yaw(std::atan2(f.x, f.z));
}

Quat yaw_onto_z(Vec3 v)
{
    if (v.x * v.x + v.z * v.z < 1e-12f) return Quat{};
    return math::quat_yaw(-std::atan2(v.x, v.z));
}

bool init(const Skeleton &skel, const SmplRest &rest, Rig &rig, const char **reason)
{
    rig.ok = false;
    auto fail = [&](const char *why) {
        if (reason != nullptr) *reason = why;
        return false;
    };
    if (skel.bones != bone::kCount || skel.bones > kMaxBones) return fail("bone count is not 116");
    rig.bones = skel.bones;
    for (int i = 0; i < rig.bones; i++) {
        rig.parent[i] = skel.parent[i];
        if (rig.parent[i] >= i) return fail("a parent does not precede its child");
        rig.ref_t[i] = skel.ref_t[i];
        rig.ref_q[i] = normalized(skel.ref_q[i]);
    }
    // The mapped hierarchy (skeleton.md).
    using namespace bone;
    const int16_t *p = rig.parent;
    bool shape = p[kHips] == kRoot && p[kSpine1] == kRoot && p[kSpine2] == kSpine1 && p[kChest] == kSpine2 &&
                 p[kNeck] == kChest && p[kHead] == kNeck && p[kEyeL] == kHead && p[kEyeR] == kHead;
    for (int s = 0; s < 2; s++) {
        shape = shape && p[kThigh[s]] == kHips && p[kShin[s]] == kThigh[s] && p[kFoot[s]] == kShin[s] &&
                p[kToe[s]] == kFoot[s] && p[kShoulder[s]] == kChest && p[kBicep[s]] == kShoulder[s] &&
                p[kForearm[s]] == kBicep[s] && p[kHand[s]] == kForearm[s] && p[kMiddle1[s]] == kHand[s];
    }
    if (!shape) return fail("hierarchy differs from the mapped player skeleton");

    // Reference model space (scale 1).
    for (int i = 0; i < rig.bones; i++) {
        const int pi = rig.parent[i];
        if (pi < 0) {
            rig.ref_model_q[i] = rig.ref_q[i];
            rig.ref_model_t[i] = rig.ref_t[i];
        } else {
            rig.ref_model_q[i] = normalized(rig.ref_model_q[pi] * rig.ref_q[i]);
            rig.ref_model_t[i] = rig.ref_model_t[pi] + rotate(rig.ref_model_q[pi], rig.ref_t[i]);
        }
    }
    for (int i = 0; i < rig.bones; i++) {
        rig.in_root[i] = i == kRoot || (i > kRoot && rig.parent[i] >= 0 && rig.in_root[rig.parent[i]]);
        rig.joint_of[i] = -1;
    }
    // The left side must be on +X in both rests (the same "left").
    if (!(rig.ref_model_t[kThigh[0]].x > 0.0f) || !(rest.joint[1].x > 0.0f)) {
        return fail("left is not +X in one of the rests");
    }

    for (int j = 0; j < kJoints; j++) {
        const int b = kJointToBone[j];
        rig.joint_of[b] = j;
        Quat d{};
        const int c = kAlignChild[j];
        if (c >= 0) {
            d = align_dirs(rig.ref_model_t[kJointToBone[c]] - rig.ref_model_t[b], rest.joint[c] - rest.joint[j]);
        } else if (c == -2) {
            const int s = j == kJointWrist[0] ? 0 : 1;
            d = align_dirs(rig.ref_model_t[kMiddle1[s]] - rig.ref_model_t[b],
                           rest.joint[j] - rest.joint[kJointElbow[s]]);
        }
        rig.align[j] = normalized(d * rig.ref_model_q[b]);
        rig.align_deg[j] = angle_deg(d);
    }
    for (int s = 0; s < 2; s++) {
        rig.upper_len[s] = length(rig.ref_t[kForearm[s]]);
        rig.lower_len[s] = length(rig.ref_t[kHand[s]]);
    }
    rig.ok = true;
    if (reason != nullptr) *reason = "ok";
    return true;
}

Vec3 two_bone_ik(Vec3 s, Vec3 e, Vec3 h, Vec3 t, Vec3 p, Vec3 *reached)
{
    const float a = length(e - s), b = length(h - e);
    Vec3 u;
    if (!normalize(t - s, &u, 1e-6f) && !normalize(h - s, &u, 1e-6f)) u = {0, -1, 0};
    float d = length(t - s);
    const float lo = std::fabs(a - b) + 1e-4f, hi = a + b - 1e-4f;
    if (d < lo) d = lo;
    if (d > hi) d = hi;
    *reached = s + u * d;
    float c = (a * a + d * d - b * b) / (2.0f * a * d);
    if (c > 1.0f) c = 1.0f;
    if (c < -1.0f) c = -1.0f;
    const float sn = std::sqrt(1.0f - c * c);
    // The bend side: the pole's direction off the shoulder–target line; for a
    // straight (collinear) pole, down, then back.
    Vec3 v;
    if (!normalize(reject(p - s, u), &v, 1e-4f) && !normalize(reject(Vec3{0, -1, 0}, u), &v, 1e-4f)) {
        normalize(reject(Vec3{0, 0, -1}, u), &v);
    }
    return s + u * (a * c) + v * (a * sn);
}

void solve(const Rig &rig, const Inputs &in, Output &out)
{
    static Quat G[kMaxBones];  // update thread only
    static Vec3 pos[kMaxBones];
    using namespace bone;
    const Quat P = normalized(in.placement);

    // 1. Global rotations, parents first.
    for (int b = kRoot; b < rig.bones; b++) {
        if (!rig.in_root[b]) continue;
        const int j = rig.joint_of[b];
        if (j >= 0) {
            Quat r = in.joint_rot[j];
            if (j == kJointHead && in.head.valid) {
                r = view_to_head(in.head.rot);
            } else if (j == kJointWrist[0] && in.grip[0].valid) {
                r = math::slerp(r, in.grip[0].rot * grip_to_wrist(0), in.grip[0].weight);
            } else if (j == kJointWrist[1] && in.grip[1].valid) {
                r = math::slerp(r, in.grip[1].rot * grip_to_wrist(1), in.grip[1].weight);
            }
            G[b] = normalized(P * r * rig.align[j]);
        } else {
            G[b] = normalized(G[rig.parent[b]] * rig.ref_q[b]);
        }
    }

    // 2. FK from a Root at the origin.
    pos[kRoot] = {};
    for (int b = kRoot + 1; b < rig.bones; b++) {
        if (!rig.in_root[b]) continue;
        const int pb = rig.parent[b];
        pos[b] = pos[pb] + rotate(G[pb], rig.ref_t[b]);
    }

    // 3. Placement: the body follows the head. The Root moves so the posed
    // eyes land on the HMD's target (horizontal) at the HMD's height.
    const Vec3 eye0 = (pos[kEyeL] + pos[kEyeR]) * 0.5f;
    const float eye_h = in.head.valid ? in.head.pos.y
                                      : 0.5f * (rig.ref_model_t[kEyeL].y + rig.ref_model_t[kEyeR].y);
    const Vec3 root_pos = {in.eye_target.x - eye0.x, eye_h - eye0.y, in.eye_target.z - eye0.z};
    for (int b = kRoot; b < rig.bones; b++) {
        if (rig.in_root[b]) pos[b] = pos[b] + root_pos;
    }
    out.eye = eye0 + root_pos;
    {
        const float dx = root_pos.x - rig.ref_model_t[kRoot].x, dz = root_pos.z - rig.ref_model_t[kRoot].z;
        out.body_offset = std::sqrt(dx * dx + dz * dz);
    }

    // 4. Arms: the hands onto the grips, relative to the posed eye.
    for (int s = 0; s < 2; s++) {
        out.ik[s] = false;
        out.hand_error[s] = 0.0f;
        const float wgt = in.grip[s].weight;
        if (!in.grip[s].valid || wgt <= 0.0f) continue;
        const Quat wr = in.grip[s].rot * grip_to_wrist(s);
        const Vec3 wrist = in.grip[s].pos + rotate(wr, grip_to_wrist_offset(s));
        const Vec3 target = out.eye + rotate(P, wrist - in.hand_origin);
        const int bi = kBicep[s], fo = kForearm[s], ha = kHand[s];
        const Vec3 S = pos[bi], E = pos[fo], H = pos[ha];
        Vec3 reached;
        const Vec3 E2 = two_bone_ik(S, E, H, target, E, &reached);
        const Quat r1 = math::quat_between(E - S, E2 - S);
        const Vec3 H1 = S + rotate(r1, H - S);
        const Quat r2 = math::quat_between(H1 - E2, reached - E2);
        // Weighted: the IK rotations blend in with the grip's weight.
        G[bi] = normalized(math::slerp(G[bi], r1 * G[bi], wgt));
        G[fo] = normalized(math::slerp(G[fo], r2 * r1 * G[fo], wgt));
        // Re-run FK below the bicep; the hand keeps its target rotation.
        for (int b = bi + 1; b < rig.bones; b++) {
            if (!descends(rig, b, bi)) continue;
            const int pb = rig.parent[b];
            if (b != fo && b != ha) G[b] = normalized(G[pb] * rig.ref_q[b]);
            pos[b] = pos[pb] + rotate(G[pb], rig.ref_t[b]);
        }
        out.ik[s] = true;
        out.hand_error[s] = length(pos[ha] - target);
    }

    // 5. Locals.
    const Quat rpq = normalized(in.root_parent_q);
    for (int b = kRoot; b < rig.bones; b++) {
        if (!rig.in_root[b]) continue;
        if (b == kRoot) {
            out.local_q[b] = normalized(conj(rpq) * G[b]);
            out.local_t[b] = rotate(conj(rpq), pos[b] - in.root_parent_t);
        } else {
            out.local_q[b] = normalized(conj(G[rig.parent[b]]) * G[b]);
            out.local_t[b] = rig.ref_t[b];
        }
    }
}

} // namespace mc2vr::body_retarget
