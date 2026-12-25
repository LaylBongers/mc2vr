// Retargeting the EgoPoser body onto the game skeleton — see body_retarget.hpp.

#include "vr/body_retarget.hpp"

#include <cmath>
#include <cstdio>

#include "vr/foot_plant.hpp"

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

// EgoPoser's knee as a hint for which way the knees point (knee_yaw()): this
// share of its yaw away from the default, that clamped to this many degrees.
// Weak: its leg drifts against the pelvis while standing (docs/body_feet.md).
constexpr float kKneeHint = 0.5f;
constexpr float kKneeHintMaxDeg = 40.0f;
// The hip height's easing time constant, s (solve() step 2c).
constexpr float kHipTau = 0.08f;
// EgoPoser's standing reference (Plant::stand_ref, solve() step 2c): learned
// from its posture while above it or less than kStandBand (a share of the
// reference) below it, over kStandTau, within kStandMin..kStandMax. Its standing pelvis reads
// 1.00-1.06 of its rest height live (its body floats a few cm above its rest
// stance, and an eye-height calibration off by a few cm shifts it by as
// much); a fixed reference below that loses as much of every crouch.
constexpr float kStandBand = 0.04f;
constexpr float kStandTau = 3.0f;
constexpr float kStandMin = 0.9f, kStandMax = 1.15f;
// The leg posture's gate: the pelvis's drop below standing f (a share of the
// standing height) bends the legs by f·(1 − exp(−(f/kPostureGate)²)): a
// noise-sized drop (~1 cm) almost nothing, from ~2·kPostureGate on all of it,
// so a crouch carries over without an offset.
constexpr float kPostureGate = 0.025f;
// The posture's smoothing time constant, s (EgoPoser's pelvis height carries
// its body's jitter; a crouch takes ~0.5 s, and the head and feet are pinned
// meanwhile).
constexpr float kPostureTau = 0.12f;
// How far the spine fit shortens the seeded Spine1 -> Head chain for a hip
// raised toward the head (m, along the head -> pelvis line): a soft cap,
// R·tanh(r/R). With the pelvis's and the head's rotations fixed the chain
// shortens by an S-bend: ~19° at the neck for 1 cm, ~38° for 3 cm, and it
// folds past ~5 cm, so beyond a few cm the knees bend instead.
constexpr float kSpineAbsorb = 0.03f;
// EgoPoser's elbow swivel counts only with its elbow at least this far (m,
// player metres) off its shoulder -> wrist axis (an about straight arm has
// no swivel).
constexpr float kSwivelMinOffset = 0.015f;

// How each joint's rest is matched (init()):
//   >= 0: direction alignment, the joint whose direction from joint j is j's
//         rest segment: the two rests differ in pose there (the arms: SMPL's
//         T-pose against the character's A-pose; the legs), so the
//         character's segment is turned to point where SMPL's does;
//   -1:   identity (rest-relative): both rests are the same neutral pose
//         there but the bones are defined differently (the torso, the
//         collars: SMPL's collar -> shoulder segment is level, the
//         character's clavicle -> upper arm slopes down ~30°; its neck is
//         nearly upright, SMPL's leans 30° forward; the ankles: both stand
//         flat-footed, but SMPL's ankle -> foot joint segment points 17-20°
//         off the character's Foot -> Toe bone, so aligning them pitched a
//         flat EgoPoser foot by that much), so EgoPoser's rotation away from
//         its rest is applied to the character's reference pose;
//   -2:   the wrist, see init().
constexpr int kAlignChild[kJoints] = {
    -1,      // pelvis
    4, 5,    // hips -> knees
    -1,      // spine1
    7, 8,    // knees -> ankles
    -1,      // spine2
    -1, -1,  // ankles: both rests stand flat-footed (see init())
    -1,      // spine3
    -1, -1,  // feet (toes): no child joint
    -1,      // neck
    -1, -1,  // collars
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

// The rotation by rotation vector w (axis · angle, radians).
Quat quat_from_rotvec(Vec3 w)
{
    const float a = length(w);
    if (a < 1e-12f) return normalized(Quat{0.5f * w.x, 0.5f * w.y, 0.5f * w.z, 1.0f});
    const float s = std::sin(0.5f * a) / a;
    return {w.x * s, w.y * s, w.z * s, std::cos(0.5f * a)};
}

// The rotation by `angle` about unit axis a.
Quat quat_axis_angle(Vec3 a, float angle) { return quat_from_rotvec(a * angle); }

// x with M x = b for a 3x3 M (columns c0, c1, c2), Cramer's rule in double;
// false when M is singular.
bool solve3(const double c[3][3], const double b[3], double x[3])
{
    auto det = [](const double *u, const double *v, const double *w) {
        return u[0] * (v[1] * w[2] - v[2] * w[1]) - v[0] * (u[1] * w[2] - u[2] * w[1]) +
               w[0] * (u[1] * v[2] - u[2] * v[1]);
    };
    const double d = det(c[0], c[1], c[2]);
    if (!(std::fabs(d) > 1e-30)) return false;
    x[0] = det(b, c[1], c[2]) / d;
    x[1] = det(c[0], b, c[2]) / d;
    x[2] = det(c[0], c[1], b) / d;
    return true;
}


// ---- bone resolution ----

// The bone-name hash (game::bone_name_hash, Lti_LazyNameHash): kept here so
// the retarget stays free of game code; the test checks the two agree.
constexpr uint32_t name_hash(const char *s)
{
    uint32_t h = 0x811c9dc5u;
    for (; *s != '\0'; s++) h = (h ^ ((uint32_t)(int32_t)(signed char)*s | 0x20u)) * 0x01000193u;
    return (h ^ 0x2au) * 0x01000193u;
}
static_assert(name_hash("Bone_Head") == 0x705c4508u);

// A bone the solve needs: its name (or a label when the name isn't
// recovered), the hash it is found by, and where it goes.
struct Wanted {
    const char *name;
    uint32_t hash;
    int Bones::*one;       // or
    int (Bones::*side)[2];
    int s;
};
constexpr Wanted named(const char *n, int Bones::*m) { return {n, name_hash(n), m, nullptr, 0}; }
constexpr Wanted named(const char *n, int (Bones::*m)[2], int s) { return {n, name_hash(n), nullptr, m, s}; }
// Unrecovered names: their hashes, the same in all 16 player skeletons
// (player_models.md).
constexpr Wanted unnamed(const char *n, uint32_t h, int (Bones::*m)[2], int s) { return {n, h, nullptr, m, s}; }

constexpr Wanted kWanted[] = {
    named("Bone_Root", &Bones::root),
    named("Bone_Hips", &Bones::hips),
    named("Bone_Spine1", &Bones::spine1),
    named("Bone_Spine2", &Bones::spine2),
    named("Bone_Chest", &Bones::chest),
    named("Bone_Neck", &Bones::neck),
    named("Bone_Head", &Bones::head),
    named("bone_eyeball_left", &Bones::eye, 0),
    named("bone_eyeball_right", &Bones::eye, 1),
    named("Bone_LThigh", &Bones::thigh, 0),
    named("Bone_RThigh", &Bones::thigh, 1),
    named("Bone_LShin", &Bones::shin, 0),
    named("Bone_RShin", &Bones::shin, 1),
    unnamed("left foot", 0x1226f58du, &Bones::foot, 0),
    unnamed("right foot", 0x3120671bu, &Bones::foot, 1),
    unnamed("left toe", 0x901f6d22u, &Bones::toe, 0),
    unnamed("right toe", 0x97234644u, &Bones::toe, 1),
    named("Bone_LShoulder", &Bones::shoulder, 0),
    named("Bone_RShoulder", &Bones::shoulder, 1),
    named("Bone_LBicep", &Bones::bicep, 0),
    named("Bone_RBicep", &Bones::bicep, 1),
    named("Bone_LForeArm", &Bones::forearm, 0),
    named("Bone_RForeArm", &Bones::forearm, 1),
    named("Bone_LHand", &Bones::hand, 0),
    named("Bone_RHand", &Bones::hand, 1),
    named("Bone_LMiddle1", &Bones::middle1, 0),
    named("Bone_RMiddle1", &Bones::middle1, 1),
    unnamed("left palm helper", 0xfa761573u, &Bones::palm, 0),
    unnamed("right palm helper", 0xf450ed0du, &Bones::palm, 1),
};

int &slot(Bones &b, const Wanted &w) { return w.one != nullptr ? b.*w.one : (b.*w.side)[w.s]; }

// The only child of `parent` (that is a leaf, if leaf_only), -1 if none or several.
int only_child(const Skeleton &skel, int parent, bool leaf_only)
{
    if (parent < 0) return -1;
    int found = -1;
    for (int i = parent + 1; i < skel.bones; i++) {
        if (skel.parent[i] != parent) continue;
        if (leaf_only) {
            bool leaf = true;
            for (int j = i + 1; j < skel.bones && leaf; j++) leaf = skel.parent[j] != i;
            if (!leaf) continue;
        }
        if (found >= 0) return -1;
        found = i;
    }
    return found;
}

char g_reason[128];  // resolve_bones' failure text (the update thread's, or a test's)

} // namespace

Quat grip_wrist_rot(const Rig &rig, int side, Quat grip_rot) { return normalized(grip_rot * rig.grip_rot[side]); }

Vec3 grip_wrist_pos(const Rig &rig, int side, Quat grip_rot, Vec3 grip_pos)
{
    return grip_pos + rotate(grip_wrist_rot(rig, side, grip_rot), rig.grip_offset[side]);
}

Quat view_to_head(Quat view) { return normalized(view * Quat{0, 1, 0, 0}); }

Quat two_hand_aim(Quat gun, Vec3 grab, Vec3 dir)
{
    // Frames (x = the grab direction, y = the up across it): the gun's own
    // (weapon space, its +Y) and the wanted one (model space, the main grip's
    // up). R maps the first onto the second.
    Vec3 gx, gy, wx, wy;
    if (!normalize(grab, &gx, 1e-8f) || !normalize(dir, &wx, 1e-8f)) return gun;
    if (!normalize(reject(Vec3{0, 1, 0}, gx), &gy, 1e-4f)) return gun;
    if (!normalize(reject(rotate(gun, Vec3{0, 1, 0}), wx), &wy, 1e-4f)) return gun;
    const Quat fg = math::quat_from_basis(gx, gy, cross(gx, gy));
    const Quat fw = math::quat_from_basis(wx, wy, cross(wx, wy));
    return normalized(fw * conj(fg));
}

Quat support_palm_in_gun(int side)
{
    // The left palm helper's axes (the mirror of the right one's): +Z along the
    // forearm (the barrel in a one-hand hold), +Y the thumb side (the gun's
    // top), -X the palm's normal. Under the barrel: the normal up (+Y), the
    // forearm forward and toward the gun's right (-X), kSupportYawDeg off the
    // barrel; +Y = Z × X.
    const float a = kSupportYawDeg * kPi / 180.0f;
    const float sa = std::sin(a), ca = std::cos(a);
    const Vec3 z = {-sa, 0.0f, ca};
    const Vec3 x = {0.0f, -1.0f, 0.0f};
    const Quat left = math::quat_from_basis(x, cross(z, x), z);
    if (side == 0) return left;
    // S·L·S, S = diag(-1, 1, 1): x and w flip with the y/z components kept.
    return normalized(Quat{left.x, -left.y, -left.z, left.w});
}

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

bool resolve_bones(const Skeleton &skel, Bones &out, const char **reason)
{
    out = Bones{};
    auto fail = [&](const char *fmt, const char *what, uint32_t n) {
        std::snprintf(g_reason, sizeof g_reason, fmt, what, (unsigned)n);
        if (reason != nullptr) *reason = g_reason;
        return false;
    };
    if (skel.bones <= 0 || skel.parent == nullptr || skel.name_hash == nullptr) {
        if (reason != nullptr) *reason = "no skeleton or no bone names";
        return false;
    }
    for (const Wanted &w : kWanted) {
        int found = -1;
        for (int i = 0; i < skel.bones; i++) {
            if (skel.name_hash[i] != w.hash) continue;
            if (found >= 0) return fail("%s (%08x) is not unique", w.name, w.hash);
            found = i;
        }
        slot(out, w) = found;
    }
    // The hierarchy fallback, for the bones without a recovered name.
    for (int s = 0; s < 2; s++) {
        if (out.foot[s] < 0 && (out.foot[s] = only_child(skel, out.shin[s], false)) >= 0) {
            out.fallback |= kFallbackFoot << s;
        }
        if (out.toe[s] < 0 && (out.toe[s] = only_child(skel, out.foot[s], false)) >= 0) {
            out.fallback |= kFallbackToe << s;
        }
        if (out.palm[s] < 0 && (out.palm[s] = only_child(skel, out.hand[s], true)) >= 0) {
            out.fallback |= kFallbackPalm << s;
        }
    }
    for (const Wanted &w : kWanted) {
        if (slot(out, w) < 0) return fail("no %s (%08x)", w.name, w.hash);
    }
    // The chains as the solve walks them (skeleton.md).
    const int16_t *p = skel.parent;
    auto child_of = [&](int b, int parent) { return p[b] == parent; };
    const Bones &b = out;
    const struct {
        int bone, parent;
        const char *what;
    } chain[] = {
        {b.hips, b.root, "Bone_Hips"},     {b.spine1, b.root, "Bone_Spine1"}, {b.spine2, b.spine1, "Bone_Spine2"},
        {b.chest, b.spine2, "Bone_Chest"}, {b.neck, b.chest, "Bone_Neck"},    {b.head, b.neck, "Bone_Head"},
        {b.eye[0], b.head, "bone_eyeball_left"}, {b.eye[1], b.head, "bone_eyeball_right"},
        {b.thigh[0], b.hips, "Bone_LThigh"}, {b.thigh[1], b.hips, "Bone_RThigh"},
        {b.shin[0], b.thigh[0], "Bone_LShin"}, {b.shin[1], b.thigh[1], "Bone_RShin"},
        {b.foot[0], b.shin[0], "the left foot"}, {b.foot[1], b.shin[1], "the right foot"},
        {b.toe[0], b.foot[0], "the left toe"}, {b.toe[1], b.foot[1], "the right toe"},
        {b.shoulder[0], b.chest, "Bone_LShoulder"}, {b.shoulder[1], b.chest, "Bone_RShoulder"},
        {b.bicep[0], b.shoulder[0], "Bone_LBicep"}, {b.bicep[1], b.shoulder[1], "Bone_RBicep"},
        {b.forearm[0], b.bicep[0], "Bone_LForeArm"}, {b.forearm[1], b.bicep[1], "Bone_RForeArm"},
        {b.hand[0], b.forearm[0], "Bone_LHand"}, {b.hand[1], b.forearm[1], "Bone_RHand"},
        {b.middle1[0], b.hand[0], "Bone_LMiddle1"}, {b.middle1[1], b.hand[1], "Bone_RMiddle1"},
        {b.palm[0], b.hand[0], "the left palm helper"}, {b.palm[1], b.hand[1], "the right palm helper"},
    };
    for (const auto &c : chain) {
        if (!child_of(c.bone, c.parent)) {
            return fail("%s (bone %u) is not under the bone the solve expects", c.what, (uint32_t)c.bone);
        }
    }
    const int joint[kJoints] = {
        b.root,                     // 0 pelvis
        b.thigh[0], b.thigh[1],     // 1/2 hips
        b.spine1,                   // 3 spine1
        b.shin[0], b.shin[1],       // 4/5 knees
        b.spine2,                   // 6 spine2
        b.foot[0], b.foot[1],       // 7/8 ankles
        b.chest,                    // 9 spine3
        b.toe[0], b.toe[1],         // 10/11 feet
        b.neck,                     // 12 neck
        b.shoulder[0], b.shoulder[1],  // 13/14 collars
        b.head,                     // 15 head
        b.bicep[0], b.bicep[1],     // 16/17 shoulders
        b.forearm[0], b.forearm[1], // 18/19 elbows
        b.hand[0], b.hand[1],       // 20/21 wrists
    };
    for (int j = 0; j < kJoints; j++) out.joint[j] = joint[j];
    const int spine[kSpineJoints + 1] = {b.spine1, b.spine2, b.chest, b.neck, b.head};
    for (int c = 0; c <= kSpineJoints; c++) out.spine[c] = spine[c];
    if (reason != nullptr) *reason = "ok";
    return true;
}

bool init(const Skeleton &skel, const SmplRest &rest, Rig &rig, const char **reason)
{
    rig.ok = false;
    auto fail = [&](const char *why) {
        if (reason != nullptr) *reason = why;
        return false;
    };
    if (skel.bones <= 0 || skel.bones > kMaxBones) return fail("more bones than kMaxBones");
    rig.bones = skel.bones;
    for (int i = 0; i < rig.bones; i++) {
        rig.parent[i] = skel.parent[i];
        if (rig.parent[i] >= i) return fail("a parent does not precede its child");
        rig.ref_t[i] = skel.ref_t[i];
        rig.ref_q[i] = normalized(skel.ref_q[i]);
    }
    if (!resolve_bones(skel, rig.bone, reason)) return false;
    const Bones &bn = rig.bone;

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
        rig.in_root[i] = i == bn.root || (i > bn.root && rig.parent[i] >= 0 && rig.in_root[rig.parent[i]]);
        rig.joint_of[i] = -1;
    }
    // The left side must be on +X in both rests (the same "left").
    if (!(rig.ref_model_t[bn.thigh[0]].x > 0.0f) || !(rest.joint[1].x > 0.0f)) {
        return fail("left is not +X in one of the rests");
    }

    for (int j = 0; j < kJoints; j++) {
        const int b = bn.joint[j];
        rig.joint_of[b] = j;
        Quat d{};
        const int c = kAlignChild[j];
        if (c >= 0) {
            d = align_dirs(rig.ref_model_t[bn.joint[c]] - rig.ref_model_t[b], rest.joint[c] - rest.joint[j]);
        } else if (c == -2) {
            const int s = j == kJointWrist[0] ? 0 : 1;
            d = align_dirs(rig.ref_model_t[bn.middle1[s]] - rig.ref_model_t[b],
                           rest.joint[j] - rest.joint[kJointElbow[s]]);
        }
        rig.align[j] = normalized(d * rig.ref_model_q[b]);
        rig.align_deg[j] = angle_deg(d);
    }
    for (int s = 0; s < 2; s++) {
        rig.upper_len[s] = length(rig.ref_t[bn.forearm[s]]);
        rig.lower_len[s] = length(rig.ref_t[bn.hand[s]]);
        rig.thigh_len[s] = length(rig.ref_t[bn.shin[s]]);
        rig.shin_len[s] = length(rig.ref_t[bn.foot[s]]);
        rig.ankle_h[s] = rig.ref_model_t[bn.foot[s]].y;
        if (!(rig.ankle_h[s] > 0.0f)) return fail("an ankle is not above the soles");
        if (std::fabs(math::norm_sq(rest.grip_rot[s]) - 1.0f) > 1e-4f) return fail("the grip rotation is not a unit quaternion");
        rig.grip_rot[s] = normalized(rest.grip_rot[s]);
        rig.grip_offset[s] = rest.grip_offset[s];
        rig.smpl_collar_to_shoulder[s] = rest.joint[kJointShoulder[s]] - rest.joint[kJointCollar[s]];
    }
    {
        const Vec3 eye = (rig.ref_model_t[bn.eye[0]] + rig.ref_model_t[bn.eye[1]]) * 0.5f;
        if (!(rest.eye_height > 0.0f)) return fail("the template has no eye height");
        rig.smpl_to_char = eye.y / rest.eye_height;
        if (!(rest.head_height > 0.0f)) return fail("the template has no head height");
        // The soles: the head joint minus its height above them.
        rig.smpl_pelvis_h = rest.joint[kJointPelvis].y - (rest.joint[kJointHead].y - rest.head_height);
        if (!(rig.smpl_pelvis_h > 0.1f)) return fail("the template's pelvis is not above its soles");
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

namespace {

// The per-frame pose under construction (update thread only).
struct Pose {
    Quat G[kMaxBones];  // model rotations
    Vec3 pos[kMaxBones];
};

// Below bone `top` (excluded): unmapped bones follow their parents with their
// reference-local rotation, mapped ones keep their global rotation (the
// retarget's definition, step 1); positions by FK with the game's lengths.
void refresh_below(const Rig &rig, Pose &p, int top)
{
    for (int b = top + 1; b < rig.bones; b++) {
        if (!rig.in_root[b] || !descends(rig, b, top)) continue;
        const int pb = rig.parent[b];
        if (rig.joint_of[b] < 0) p.G[b] = normalized(p.G[pb] * rig.ref_q[b]);
        p.pos[b] = p.pos[pb] + rotate(p.G[pb], rig.ref_t[b]);
    }
}

// FK of the whole Root subtree from the Root at root_t.
void fk_from(const Rig &rig, Pose &p, Vec3 root_t)
{
    p.pos[rig.bone.root] = root_t;
    for (int b = rig.bone.root + 1; b < rig.bones; b++) {
        if (!rig.in_root[b]) continue;
        const int pb = rig.parent[b];
        p.pos[b] = p.pos[pb] + rotate(p.G[pb], rig.ref_t[b]);
    }
}

// The eye midpoint's offset from the head bone, in the head bone's frame
// (the eyes are the head's children; skeleton.md).
Vec3 eye_offset(const Rig &rig) { return (rig.ref_t[rig.bone.eye[0]] + rig.ref_t[rig.bone.eye[1]]) * 0.5f; }

// FK of the spine chain from Spine1's current position.
void fk_spine(const Rig &rig, Pose &p)
{
    for (int c = 0; c < kSpineJoints; c++) {
        const int b = rig.bone.spine[c], child = rig.bone.spine[c + 1];
        p.pos[child] = p.pos[b] + rotate(p.G[b], rig.ref_t[child]);
    }
}

// Step 2b: the spine chain onto the head target, with the smallest change of
// the local rotations. Linearised, joint i turning by the small rotation ω_i
// (model frame) moves the head by ω_i × r_i (r_i = head − joint i), and the
// head joint's local rotation changes by −Σω_i (the head's global rotation is
// the HMD's). Minimising Σ|ω_i|² + |Σω_i|² subject to Σ ω_i × r_i = e gives
// ω_i = (r_i − c) × λ, c = Σr_i / (n + 1), with λ from a 3x3 system; damped
// (Levenberg) for the near-null direction along a straight chain, iterated
// (Gauss-Newton) to the exact target.
void fit_spine(const Rig &rig, Pose &p, Vec3 head_target)
{
    constexpr int kIterations = 24;
    constexpr float kTolerance = 2e-6f;  // m
    constexpr double kMaxStep = 0.25;    // rad per joint per iteration
    for (int it = 0; it < kIterations; it++) {
        const Vec3 head = p.pos[rig.bone.head];
        const Vec3 e = head_target - head;
        if (length(e) < kTolerance) break;
        Vec3 r[kSpineJoints], c{};
        for (int i = 0; i < kSpineJoints; i++) {
            r[i] = head - p.pos[rig.bone.spine[i]];
            c = c + r[i];
        }
        c = c * (1.0f / (float)(kSpineJoints + 1));
        // Columns: the head's motion for λ = each unit axis.
        double m[3][3];
        const Vec3 axis[3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
        double trace = 0;
        for (int k = 0; k < 3; k++) {
            Vec3 col{};
            for (int i = 0; i < kSpineJoints; i++) col = col + cross(cross(r[i] - c, axis[k]), r[i]);
            m[k][0] = col.x;
            m[k][1] = col.y;
            m[k][2] = col.z;
            trace += m[k][k];
        }
        // J·M⁻¹·Jᵀ is positive semi-definite: damp by a small share of its trace.
        const double mu = 1e-3 * trace;
        for (int k = 0; k < 3; k++) m[k][k] += mu;
        const double rhs[3] = {e.x, e.y, e.z};
        double l[3];
        if (!solve3(m, rhs, l)) break;
        const Vec3 lambda = {(float)l[0], (float)l[1], (float)l[2]};
        Vec3 w[kSpineJoints];
        double biggest = 0;
        for (int i = 0; i < kSpineJoints; i++) {
            w[i] = cross(r[i] - c, lambda);
            biggest = std::fmax(biggest, (double)length(w[i]));
        }
        const float step = biggest > kMaxStep ? (float)(kMaxStep / biggest) : 1.0f;
        // Joint i turns its segment and every segment after it.
        for (int i = 0; i < kSpineJoints; i++) {
            const Quat q = quat_from_rotvec(w[i] * step);
            for (int k = i; k < kSpineJoints; k++) p.G[rig.bone.spine[k]] = normalized(q * p.G[rig.bone.spine[k]]);
        }
        fk_spine(rig, p);
    }
}

// A leg whose knee turns about a hinge axis (unit, model space; positive =
// flexion): the hip–ankle distance² at knee angle φ (from the current pose) is
// base + A·cos φ + B·sin φ = base + R·cos(φ − φ0).
struct Leg {
    Vec3 hip, upper, lower;  // thigh and shin vectors
    Vec3 hinge;
    float base, A, B, R;
    float reach() const { return std::sqrt(std::fmax(0.0f, base + R)); }  // the straightest (φ = φ0)
};

Leg leg_of(const Rig &rig, const Pose &p, int side, Vec3 hinge)
{
    Leg l;
    l.hip = p.pos[rig.bone.thigh[side]];
    l.upper = p.pos[rig.bone.shin[side]] - l.hip;
    l.lower = p.pos[rig.bone.foot[side]] - p.pos[rig.bone.shin[side]];
    l.hinge = hinge;
    // upper·Rot(φ)·lower = upper·l_par + cos φ · upper·l_perp + sin φ · upper·(hinge × l_perp).
    const Vec3 l_par = hinge * dot(l.lower, hinge), l_perp = l.lower - l_par;
    l.base = dot(l.upper, l.upper) + dot(l.lower, l.lower) + 2.0f * dot(l.upper, l_par);
    l.A = 2.0f * dot(l.upper, l_perp);
    l.B = 2.0f * dot(l.upper, cross(hinge, l_perp));
    l.R = std::sqrt(l.A * l.A + l.B * l.B);
    return l;
}

// Step 3: one leg onto its ankle target. The knee turns about the hinge by
// the angle that makes the hip–ankle distance the target's (the solution on
// the flexed side of the straightest configuration; straight out of reach),
// then the thigh swings the ankle onto the target line. The foot keeps its
// rotation. *flex: the knee's angle away from the straightest, radians.
void fit_leg(const Rig &rig, Pose &p, int side, Vec3 target, const Leg &l, float *flex)
{
    const int th = rig.bone.thigh[side], sh = rig.bone.shin[side];
    float phi = 0.0f;
    *flex = 0.0f;
    if (l.R > 1e-9f) {
        const float d = length(target - l.hip);
        const float cosv = std::fmax(-1.0f, std::fmin(1.0f, (d * d - l.base) / l.R));  // cos(φ − φ0)
        *flex = std::acos(cosv);  // away from the straightest
        phi = std::atan2(l.B, l.A) + *flex;
        if (phi > kPi) phi -= 2.0f * kPi;
        if (phi < -kPi) phi += 2.0f * kPi;
    }
    const Quat bend = quat_axis_angle(l.hinge, phi);
    const Vec3 ankle = l.hip + l.upper + rotate(bend, l.lower);
    const Quat swing = math::quat_between(ankle - l.hip, target - l.hip);
    p.G[th] = normalized(swing * p.G[th]);
    p.G[sh] = normalized(swing * bend * p.G[sh]);
    p.pos[sh] = l.hip + rotate(p.G[th], rig.ref_t[sh]);
    refresh_below(rig, p, sh);
}

// A leg seeded from the reference pose: the thigh and shin turned to the
// knee yaw, the foot to the foot yaw (model radians, away from the reference
// pose) rolled by pitch about its lateral axis (positive: the heel up, the
// toe flat under it; negative: the toes up, the toe following the foot); FK below the thigh. The leg's hinge is the reference
// knee axis (+X) turned to the knee yaw.
void seed_leg(const Rig &rig, Pose &p, int side, float knee_yaw, float foot_yaw, float pitch)
{
    const int th = rig.bone.thigh[side], sh = rig.bone.shin[side], fo = rig.bone.foot[side], to = rig.bone.toe[side];
    const Quat yk = math::quat_yaw(knee_yaw);
    p.G[th] = normalized(yk * rig.ref_model_q[th]);
    p.G[sh] = normalized(yk * rig.ref_model_q[sh]);
    const Quat yf = math::quat_yaw(foot_yaw);
    p.G[fo] = normalized(quat_axis_angle(rotate(yf, Vec3{1, 0, 0}), pitch) * yf * rig.ref_model_q[fo]);
    // On the toes (the heel lifted) the toes stay on the floor; otherwise
    // (rolled onto the heel, or in the air) they follow the foot.
    p.G[to] = normalized(pitch > 0.0f ? yf * rig.ref_model_q[to] : p.G[fo] * rig.ref_q[to]);
    p.pos[sh] = p.pos[th] + rotate(p.G[th], rig.ref_t[sh]);
    refresh_below(rig, p, sh);
}

// ---- two-bone limbs' swivel --------------------------------------------------------------

// A limb's swivel frame: the axis n (root -> end) and the reference ref (a
// limb's fixed reference direction across n). The same rule in EgoPoser's
// limb and ours, so a swivel carries from one to the other.
struct SwivelFrame {
    Vec3 n, ref;
};
bool swivel_frame(Vec3 root, Vec3 end, Vec3 ref_dir, SwivelFrame *f)
{
    return normalize(end - root, &f->n, 1e-6f) && normalize(reject(ref_dir, f->n), &f->ref, 1e-3f);
}
// The middle joint's turn about the axis from the reference (radians); false
// within min_off of the axis (a straight limb: undefined).
bool swivel_angle(const SwivelFrame &f, Vec3 root, Vec3 mid, float min_off, float *psi)
{
    Vec3 off;
    if (!normalize(reject(mid - root, f.n), &off, min_off)) return false;
    *psi = std::atan2(dot(cross(f.ref, off), f.n), dot(f.ref, off));
    return true;
}
// The direction across the axis at swivel psi.
Vec3 swivel_dir(const SwivelFrame &f, float psi) { return f.ref * std::cos(psi) + cross(f.n, f.ref) * std::sin(psi); }
// The swivel reported positive outward: the outward lateral's turn about the
// axis sets the sign (+ when the axis runs along the lateral).
float swivel_outward_deg(const SwivelFrame &f, float psi, float pelvis_yaw, int side)
{
    const Vec3 out_lat = rotate(math::quat_yaw(pelvis_yaw), Vec3{side == 0 ? 1.0f : -1.0f, 0, 0});
    const float t = dot(cross(f.ref, out_lat), f.n);
    return (std::fabs(t) > 0.1f && t < 0.0f ? -psi : psi) * 180.0f / kPi;
}
// The limbs' references: the arms down tilted a little back (an arm hanging
// straight down still has one), the legs the body's forward (knees point
// forward).
Vec3 arm_reference(float pelvis_yaw)
{
    Vec3 r;
    normalize(Vec3{0, -1, 0} + rotate(math::quat_yaw(pelvis_yaw), Vec3{0, 0, -0.35f}), &r);
    return r;
}
Vec3 leg_reference(float pelvis_yaw) { return rotate(math::quat_yaw(pelvis_yaw), Vec3{0, 0, 1}); }

// The knee's yaw: halfway between the pelvis's and the foot's, pulled toward
// EgoPoser's knee (its swivel carried onto our leg, has_ego, as the yaw
// ego_yaw of that knee direction) by kKneeHint of their difference, that
// difference clamped to kKneeHintMaxDeg. *hint_deg: the pull, degrees.
float knee_yaw(float pelvis_yaw, float foot_yaw, bool has_ego, float ego_yaw, float *hint_deg)
{
    const float base = foot_plant::wrap(pelvis_yaw + 0.5f * foot_plant::wrap(foot_yaw - pelvis_yaw));
    *hint_deg = 0.0f;
    if (!has_ego) return base;
    const float most = kKneeHintMaxDeg * kPi / 180.0f;
    const float d = std::fmax(-most, std::fmin(most, foot_plant::wrap(ego_yaw - base)));
    *hint_deg = kKneeHint * d * 180.0f / kPi;
    return foot_plant::wrap(base + kKneeHint * d);
}

float local_change_deg(Quat seed_parent, Quat seed, Quat parent, Quat q)
{
    return angle_deg(conj(conj(seed_parent) * seed) * (conj(parent) * q));
}

} // namespace

EgoFeatures ego_features(const Rig &rig, const Inputs &in)
{
    EgoFeatures f;
    const Quat P = normalized(in.placement);
    for (int j = 0; j < kJoints; j++) f.rot[j] = normalized(P * in.joint_rot[j]);
    // The pelvis's rotation is rest-relative (its alignment is its reference
    // rotation), so its model yaw away from the reference is P · R_pelvis's.
    f.pelvis_yaw = foot_plant::yaw_angle(f.rot[kJointPelvis]);
    const Vec3 down = rotate(P, in.joint_pos[kJointPelvis] - in.joint_pos[kJointHead]);
    f.pelvis_dist = length(down);
    if (!normalize(down, &f.pelvis_dir, 1e-4f)) f.pelvis_dir = {0, -1, 0};
    // The leg posture: the pelvis's height above the floor over EgoPoser's
    // standing pelvis height, both in player metres. The server feeds the
    // template the head scaled by s = template eye / player eye and unscales
    // its positions, so its standing pelvis is smpl_pelvis_h / s, and s = k /
    // smpl_to_char (k: the player -> character scale, the same player eye
    // height). The pelvis's height comes from the tracked head and EgoPoser's
    // torso, its best-constrained part; its feet (contact errors, rising
    // when looking down) don't enter.
    if (in.scale > 0.0f && rig.smpl_pelvis_h > 0.0f) {
        const float stand = rig.smpl_pelvis_h * rig.smpl_to_char / in.scale;
        f.posture = in.joint_pos[kJointPelvis].y / stand;
    }
    auto joint = [&](int j) { return rotate(P, in.joint_pos[j]); };
    for (int s = 0; s < 2; s++) {
        // The collar's rotation relative to its chest applied to the
        // template's rest collar -> shoulder vector, minus that vector.
        const Quat local = conj(in.joint_rot[kJointChest]) * in.joint_rot[kJointCollar[s]];
        const Vec3 r = rig.smpl_collar_to_shoulder[s];
        f.collar_disp[s] = (rotate(local, r) - r) * rig.smpl_to_char;
        SwivelFrame fr;
        if (swivel_frame(joint(kJointShoulder[s]), joint(kJointWrist[s]), arm_reference(f.pelvis_yaw), &fr) &&
            swivel_angle(fr, joint(kJointShoulder[s]), joint(kJointElbow[s]), kSwivelMinOffset, &f.elbow[s])) {
            f.elbow_ok[s] = true;
            f.elbow_out_deg[s] = swivel_outward_deg(fr, f.elbow[s], f.pelvis_yaw, s);
        }
        if (swivel_frame(joint(kJointHip[s]), joint(kJointAnkle[s]), leg_reference(f.pelvis_yaw), &fr) &&
            swivel_angle(fr, joint(kJointHip[s]), joint(kJointKnee[s]), kSwivelMinOffset, &f.knee[s])) {
            f.knee_ok[s] = true;
            f.knee_out_deg[s] = swivel_outward_deg(fr, f.knee[s], f.pelvis_yaw, s);
        }
    }
    return f;
}

void solve(const Rig &rig, const Inputs &in, Plant &plant, Output &out)
{
    const EgoFeatures ego = ego_features(rig, in);
    static Pose pose;  // update thread only
    Quat *G = pose.G;
    Vec3 *pos = pose.pos;
    const Bones &bn = rig.bone;
    const Quat P = normalized(in.placement);
    const float k = in.scale;

    // 1. Seed: global rotations, parents first. The legs aren't EgoPoser's:
    // they are seeded from the reference pose at the pelvis's yaw (the feet's
    // own yaws once they are decided, step 3).
    auto is_leg = [&](int b) {
        for (int s = 0; s < 2; s++)
            if (b == bn.thigh[s] || b == bn.shin[s] || b == bn.foot[s] || b == bn.toe[s]) return true;
        return false;
    };
    const float pelvis_yaw = ego.pelvis_yaw;
    const bool seated = in.seated.on && in.seated.anim_q != nullptr;
    // The legs turned toward the travel direction at the hip joints
    // (foot_plant::legs_turn: diagonal motion sagittal for the legs, the
    // femurs rotating about their axes); the pelvis and the spine keep
    // EgoPoser's rotations (no waist twist).
    float travel = 0.0f;
    const float turn = in.head.valid && !seated ? foot_plant::legs_turn(in, plant, pelvis_yaw, &travel) : 0.0f;
    const float legs_yaw = foot_plant::wrap(pelvis_yaw + turn);
    for (int b = bn.root; b < rig.bones; b++) {
        if (!rig.in_root[b]) continue;
        const int j = rig.joint_of[b];
        if (seated && (b == bn.root || b == bn.hips || is_leg(b))) {
            G[b] = normalized(in.seated.anim_q[b]);  // the seat animation's
        } else if (j >= 0 && is_leg(b)) {
            G[b] = normalized(math::quat_yaw(legs_yaw) * rig.ref_model_q[b]);
        } else if (j >= 0) {
            Quat r = ego.rot[j];  // the seed (EgoFeatures::rot)
            if (j == kJointHead && in.head.valid) {
                r = P * view_to_head(in.head.rot);
            } else if (j == kJointWrist[0] && in.grip[0].valid) {
                r = math::slerp(r, P * grip_wrist_rot(rig, 0, in.grip[0].rot), in.grip[0].weight);
            } else if (j == kJointWrist[1] && in.grip[1].valid) {
                r = math::slerp(r, P * grip_wrist_rot(rig, 1, in.grip[1].rot), in.grip[1].weight);
            }
            G[b] = normalized(r * rig.align[j]);
        } else {
            G[b] = normalized(G[rig.parent[b]] * rig.ref_q[b]);
        }
    }
    auto eye_now = [&]() { return (pos[bn.eye[0]] + pos[bn.eye[1]]) * 0.5f; };
    for (int s = 0; s < 2; s++) {
        out.foot_error[s] = 0.0f;
        out.foot_reach[s] = false;
        out.foot_target[s] = {};
        out.foot_mode[s] = FootMode::kPlanted;
        out.slide[s] = 0.0f;
        out.step_why[s] = StepWhy::kNone;
        out.knee_hint_deg[s] = 0.0f;
    }
    out.pelvis_speed = 0.0f;
    out.leg_gap[0] = out.leg_gap[1] = 0.0f;
    out.gait = false;
    out.cycle_hz = out.duty = 0.0f;
    out.knee_swivel_ego_deg[0] = out.knee_swivel_ego_deg[1] = 0.0f;
    out.crossing_fixed[0] = out.crossing_fixed[1] = false;
    out.reach_drop = 0.0f;
    out.reach_drop_capped = out.posture_capped = false;
    out.stance_carry = out.stance_demand = out.slip = 0.0f;
    out.stride = out.stride_human = 0.0f;
    for (int s = 0; s < 2; s++) {
        out.touchdown[s] = out.liftoff[s] = false;
        out.gait_lead[s] = out.foot_pitch_deg[s] = 0.0f;
        out.td_lateral[s] = out.swing_heel[s] = 0.0f;
    }
    out.travel_deg = travel * 180.0f / kPi;
    out.legs_turn_deg = turn * 180.0f / kPi;
    out.spine_twist_deg = 0.0f;
    for (int s = 0; s < 2; s++) out.hip_rot_deg[s] = out.abduct_deg[s] = out.td_progression_deg[s] = 0.0f;
    out.lateral_limit = out.swing_knee_human_deg = out.swing_heel_human = 0.0f;
    out.posture_on = false;
    out.posture_raw = out.stand_ref = out.posture = 0.0f;
    out.hip_below_naive = out.hip_below_posture = out.hip_below_posed = 0.0f;
    out.spine_took = out.knees_took = 0.0f;
    out.knee_flex_deg[0] = out.knee_flex_deg[1] = 0.0f;
    for (float &d : out.spine_bend_deg) d = 0.0f;
    out.eye_error = 0.0f;
    out.pelvis_offset = 0.0f;

    if (!in.head.valid) {
        fk_from(rig, pose, seated ? in.seated.root_t : rig.ref_model_t[bn.root]);
    } else if (seated) {
        // 2 (seated). The Root on the seat animation's pelvis; the chain onto
        // the head target from there. The legs keep their animated rotations.
        const Vec3 head_target = in.eye_target - rotate(G[bn.head], eye_offset(rig));
        fk_from(rig, pose, in.seated.root_t);
        Quat seed[kSpineJoints + 1];
        for (int c = 0; c <= kSpineJoints; c++) seed[c] = G[bn.spine[c]];
        fit_spine(rig, pose, head_target);
        for (int c = 0; c <= kSpineJoints; c++) {
            const int b = bn.spine[c];
            const Quat seed_parent = c == 0 ? G[bn.root] : seed[c - 1];
            out.spine_bend_deg[c] = local_change_deg(seed_parent, seed[c], G[rig.parent[b]], G[b]);
        }
        refresh_below(rig, pose, bn.spine1);
        out.eye_error = length(eye_now() - in.eye_target);
    } else {
        // 2a. The head bone's target, and the Root along EgoPoser's head ->
        // pelvis direction where the seeded Spine1 -> Head chain spans to it.
        const Vec3 head_target = in.eye_target - rotate(G[bn.head], eye_offset(rig));
        fk_from(rig, pose, Vec3{});
        const float span = length(pos[bn.head] - pos[bn.spine1]);
        const Vec3 ego_down = ego.pelvis_dir * ego.pelvis_dist;
        const Vec3 u = ego.pelvis_dir;
        // |u·t + o| = span, o = the Root -> Spine1 offset; the far root.
        const Vec3 o = pos[bn.spine1] - pos[bn.root];
        const float uo = dot(u, o);
        const float t = -uo + std::sqrt(std::fmax(0.0f, uo * uo - dot(o, o) + span * span));
        Vec3 root_t = head_target + u * t;
        fk_from(rig, pose, root_t);

        // The legs' targets (procedural stepping, vr/foot_plant.cpp): a
        // planted foot's place in the world, or a step toward its rest spot
        // under the Root. The legs' reach: the reference leg's straightest
        // configuration about its knee hinge.
        float ground_ankle[2], leg_length[2];
        for (int s = 0; s < 2; s++) {
            ground_ankle[s] = in.ground_y + rig.ankle_h[s];
            leg_length[s] = rig.thigh_len[s] + rig.shin_len[s];
        }
        foot_plant::Stance st;
        foot_plant::begin(rig, in, plant, root_t, pelvis_yaw, legs_yaw, ground_ankle, st);
        Leg leg[2];
        for (int s = 0; s < 2; s++) leg[s] = leg_of(rig, pose, s, rotate(math::quat_yaw(legs_yaw), Vec3{1, 0, 0}));
        // 2c. The hip height, the one owner of the pelvis's height in every
        // mode (standing, crouching, stepping, the gait cycle): EgoPoser
        // decides the leg posture, the character's proportions the geometry.
        // The straight-legged Root: the height where each leg, straight down
        // from its hip joint to its rest place on the ground (the stance, not
        // the feet: where the feet are doesn't move the hips), just reaches;
        // the binding leg's. EgoPoser's posture (its pelvis's drop below its
        // standing reference, gated, smoothed; 1 = standing) scales the
        // Root's height above the ground from there. The Root moves along the
        // head -> pelvis line to that height, from where the seeded spine
        // spans to the head:
        //   - a raise (the seeded spine is taller than the head allows above
        //     the posture's hip: looking down, leaning, a lower head than
        //     calibrated) shortens the chain, only as far as the spine takes
        //     it (soft cap kSpineAbsorb); the rest stays below, bending the
        //     knees (a real crouch);
        //   - a drop (the head higher than the posture's hip and the seeded
        //     spine reach) stretches it, no farther than the chain straight.
        // The feet don't move the pelvis: they are planned at this height
        // (foot_plant: the gait cycle's human stride, the feet rolled toward
        // the hip and the straight leg pointing at what the hip can't reach;
        // the stepper's spots pulled into reach, a foot out of reach rolled
        // or stepped). A drop
        // for the feet (before 2026-12-25) had only the spine's last
        // centimetre before straight to work with, where its bend is singular:
        // walking, it pumped and snapped the chest every step. The offset eases
        // (kHipTau) so the chest doesn't snap.
        const Vec3 root_seeded = root_t;
        {
            // The standing reference learns while EgoPoser stands near it;
            // the drop below it, gated, is the posture.
            const float dt = std::fmax(0.0f, in.dt);
            const bool easing = plant.started && dt > 0.0f;
            const float p = ego.posture;
            if (easing && p > plant.stand_ref * (1.0f - kStandBand)) {
                plant.stand_ref += (p - plant.stand_ref) * (1.0f - std::exp(-dt / kStandTau));
                plant.stand_ref = std::fmax(kStandMin, std::fmin(kStandMax, plant.stand_ref));
            }
            const float f = 1.0f - p / plant.stand_ref;
            const float g = f / kPostureGate;
            const float bent = f > 0.0f ? std::fmin(1.0f, f * (1.0f - std::exp(-g * g))) : 0.0f;
            const float p_now = 1.0f - bent;
            if (easing) {
                plant.posture += (p_now - plant.posture) * (1.0f - std::exp(-dt / kPostureTau));
            } else {
                plant.posture = p_now;
            }
        }
        float straight_y = 1e30f;
        for (int s = 0; s < 2; s++) {
            const Vec3 h = pos[bn.thigh[s]];
            const float dx = st.rest[s].x - h.x, dz = st.rest[s].z - h.z;
            const float r = leg[s].reach();
            const float vert = std::sqrt(std::fmax(0.0f, r * r - dx * dx - dz * dz));
            straight_y = std::fmin(straight_y, root_t.y + (ground_ankle[s] + vert - h.y));
        }
        const float posture_y = in.ground_y + plant.posture * (straight_y - in.ground_y);
        out.posture_raw = ego.posture;
        out.stand_ref = plant.stand_ref;
        out.posture = plant.posture;
        out.posture_on = true;
        out.hip_below_naive = straight_y - root_t.y;
        out.hip_below_posture = straight_y - posture_y;
        float d_post = 0.0f, d_split = 0.0f;
        float most = 0.0f;
        if (u.y < -1e-3f) {
            d_post = (root_t.y - posture_y) / -u.y;
            d_split = d_post < 0.0f ? -kSpineAbsorb * std::tanh(-d_post / kSpineAbsorb) : d_post;
            float chain = 0.0f;
            for (int c = 0; c < kSpineJoints; c++) chain += length(rig.ref_t[bn.spine[c + 1]]);
            const Vec3 a = pos[bn.spine1] - head_target;
            const float ua = dot(u, a);
            most = std::fmax(0.0f, -ua + std::sqrt(std::fmax(0.0f, ua * ua - dot(a, a) + chain * chain)));
            // Diagnostic only: how far the feet would pull the Root farther
            // down the line (the reach drop before 2026-12-25), past the
            // posture's offset: |v - m·d| = reach for the farther foot, a
            // planted foot rolled to the most toward the hip, a stepping
            // foot's target moving with the Root horizontally. ~0 while the
            // stride is planned within the legs' reach.
            float d_reach = -1e30f;
            for (int s = 0; s < 2; s++) {
                const Vec3 w = foot_plant::nearest_ankle(rig, in, plant.foot[s], st, s, ground_ankle[s],
                                                         pos[bn.thigh[s]]);
                const Vec3 v = w - pos[bn.thigh[s]];
                const Vec3 m = plant.foot[s].mode == FootMode::kStep ? Vec3{0, u.y, 0} : u;
                const float reach = leg[s].reach();
                const float c = dot(v, v) - reach * reach;
                const float qa = dot(m, m), qb = -2.0f * dot(m, v);
                const float disc = qb * qb - 4.0f * qa * c;
                if (qa < 1e-9f || disc < 0.0f) continue;
                d_reach = std::fmax(d_reach, (-qb - std::sqrt(disc)) / (2.0f * qa));
            }
            out.reach_drop = std::fmax(0.0f, d_reach - d_split);
            out.reach_drop_capped = d_reach > most;
        }
        {
            const float target = std::fmin(d_split, most);
            const float dt = std::fmax(0.0f, in.dt);
            float eased = target;
            if (plant.started && dt > 0.0f) eased = plant.hip_offset + (target - plant.hip_offset) * (1.0f - std::exp(-dt / kHipTau));
            eased = std::fmin(eased, most);  // never past the straight spine
            plant.hip_offset = eased;
            out.posture_capped = d_split > most;
            out.spine_took = -eased;
            out.knees_took = d_split - d_post;
            if (eased != 0.0f) {
                root_t = root_t + u * eased;
                fk_from(rig, pose, root_t);
            }
            out.hip_below_posed = straight_y - root_t.y;
        }
        out.pelvis_offset = length(root_t - (head_target + ego_down * k));

        // 2b. The chain onto the head target.
        Quat seed[kSpineJoints + 1];
        for (int c = 0; c <= kSpineJoints; c++) seed[c] = G[bn.spine[c]];
        fit_spine(rig, pose, head_target);
        for (int c = 0; c <= kSpineJoints; c++) {
            const int b = bn.spine[c];
            const Quat seed_parent = c == 0 ? G[bn.root] : seed[c - 1];
            out.spine_bend_deg[c] = local_change_deg(seed_parent, seed[c], G[rig.parent[b]], G[b]);
        }
        refresh_below(rig, pose, bn.spine1);
        // The twist the solve added between the pelvis and the chest (the
        // Root keeps its seed): the chest's yaw against its seed's.
        out.spine_twist_deg =
            foot_plant::wrap(foot_plant::yaw_angle(G[bn.chest] * conj(rig.ref_model_q[bn.chest])) -
                             foot_plant::yaw_angle(seed[2] * conj(rig.ref_model_q[bn.chest]))) * 180.0f / kPi;

        // 3. Legs: the stride at this hip (the gait cycle's, or which planted
        // feet step: out of reach, too far from their spots, or turned too
        // far), then each ankle onto its target. The leg is seeded at its knee yaw, the foot flat at its yaw.
        const Vec3 moved = root_t - root_seeded;
        Vec3 hip[2];
        float reach[2];
        for (int s = 0; s < 2; s++) {
            st.spot[s] = st.spot[s] + Vec3{moved.x, 0.0f, moved.z};
            hip[s] = pos[bn.thigh[s]];  // the Root moved (the hip height); the leg's shape didn't
            reach[s] = leg[s].reach();
            out.leg_gap[s] = (hip[s].y - ground_ankle[s]) - reach[s];
        }
        foot_plant::decide(rig, in, plant, st, ground_ankle, hip, reach, leg_length, out.step_why, &out);
        // The gait's shape (diagnostic): a touchdown's or lift-off's ankle
        // target ahead of the hip joints' midpoint along the motion.
        const Vec3 hip_mid = (hip[0] + hip[1]) * 0.5f;
        Vec3 motion = rotate(conj(in.world_q), plant.velocity);
        motion.y = 0.0f;
        if (!normalize(motion, &motion, 1e-4f)) motion = {};
        for (int s = 0; s < 2; s++) {
            FootPlant &f = plant.foot[s];
            float foot_yaw = 0.0f, pitch = 0.0f;
            const Vec3 target = foot_plant::advance(rig, in, f, st, s, ground_ankle[s], hip[s], reach[s], &foot_yaw,
                                                    &pitch);
            out.liftoff[s] = out.step_why[s] == StepWhy::kGait;
            if (out.touchdown[s] || out.liftoff[s]) out.gait_lead[s] = dot(target - hip_mid, motion);
            if (out.touchdown[s]) {
                const Vec3 outward = rotate(math::quat_yaw(legs_yaw), Vec3{s == 0 ? 1.0f : -1.0f, 0, 0});
                out.td_lateral[s] = dot(target - hip[s], outward);
                if (motion.x * motion.x + motion.z * motion.z > 0.5f)
                    out.td_progression_deg[s] =
                        foot_plant::wrap(foot_yaw - std::atan2(motion.x, motion.z)) * 180.0f / kPi;
            }
            out.swing_heel[s] = f.mode == FootMode::kStep ? f.heel_h : 0.0f;
            out.foot_pitch_deg[s] = pitch * 180.0f / kPi;
            // EgoPoser's knee swivel carried onto our leg (hip -> foot target),
            // as the yaw of that knee direction.
            float ego_knee_yaw = 0.0f;
            bool has_ego_knee = false;
            SwivelFrame lf;
            if (ego.knee_ok[s] && swivel_frame(hip[s], target, leg_reference(legs_yaw), &lf)) {
                const Vec3 kd = swivel_dir(lf, ego.knee[s]);
                if (kd.x * kd.x + kd.z * kd.z > 1e-4f) {
                    ego_knee_yaw = std::atan2(kd.x, kd.z);
                    has_ego_knee = true;
                }
            }
            out.knee_swivel_ego_deg[s] = ego.knee_ok[s] ? ego.knee_out_deg[s] : 0.0f;
            const float ky = knee_yaw(legs_yaw, foot_yaw, has_ego_knee, ego_knee_yaw, &out.knee_hint_deg[s]);
            seed_leg(rig, pose, s, ky, foot_yaw, pitch);
            const Leg l = leg_of(rig, pose, s, rotate(math::quat_yaw(ky), Vec3{1, 0, 0}));
            out.foot_target[s] = target;
            // Within 1 mm: a planted foot rolled just into reach (foot_plant's
            // roll, to 0.1 mm) stands on a straight leg, not out of reach.
            out.foot_reach[s] = length(target - l.hip) <= l.reach() + 1e-3f;
            float flex = 0.0f;
            fit_leg(rig, pose, s, target, l, &flex);
            out.knee_flex_deg[s] = flex * 180.0f / kPi;
            // The hip against the pelvis (EgoPoser's facing): its rotation
            // (the knee's hinge yaw, + external) and abduction (the
            // thigh out of the pelvis's sagittal plane, + out).
            {
                const float sign = s == 0 ? 1.0f : -1.0f;
                out.hip_rot_deg[s] = sign * foot_plant::wrap(ky - pelvis_yaw) * 180.0f / kPi;
                Vec3 thigh;
                if (normalize(pos[bn.shin[s]] - pos[bn.thigh[s]], &thigh, 1e-6f)) {
                    const Vec3 outward = rotate(math::quat_yaw(pelvis_yaw), Vec3{sign, 0, 0});
                    out.abduct_deg[s] = std::asin(std::fmax(-1.0f, std::fmin(1.0f, dot(thigh, outward)))) * 180.0f / kPi;
                }
            }
            out.foot_error[s] = length(pos[bn.foot[s]] - target);
            out.slide[s] = foot_plant::settle(in, f, pos[bn.foot[s]]);
            out.foot_mode[s] = f.mode;
        }
        out.pelvis_speed = std::sqrt(plant.velocity.x * plant.velocity.x + plant.velocity.z * plant.velocity.z);
        out.eye_error = length(eye_now() - in.eye_target);
    }
    out.eye = eye_now();

    // 3b. Collars: the shoulder joint placed by EgoPoser's shoulder
    // displacement, not its collar angle. The same rotation moves the far end
    // of a longer or differently sloped clavicle farther and elsewhere (the
    // character's clavicle reaches 0.175 m out and slopes ~30° down, the
    // template's collar -> shoulder segment is shorter and level), carrying
    // the shoulders forward when reaching ahead and bending the arms
    // (docs/body_retarget.md "Collars"). EgoPoser's displacement: its
    // collar's rotation relative to its chest applied to the template's rest
    // collar -> shoulder vector, minus that vector (chest frame, template
    // metres), scaled by the body scale. The character's clavicle starts from
    // its rest orientation under the posed chest and swings (length kept) so
    // its shoulder joint points at the rest place moved by that displacement.
    if (in.head.valid) {
        const Quat C = normalized(G[bn.chest] * conj(rig.ref_model_q[bn.chest]));
        for (int s = 0; s < 2; s++) {
            const int cl = bn.shoulder[s], bi = bn.bicep[s];
            const Vec3 d = ego.collar_disp[s];
            const Vec3 rest_bicep = pos[bn.chest] + rotate(C, rig.ref_model_t[bi] - rig.ref_model_t[bn.chest]);
            const Vec3 aim = rest_bicep + rotate(C, d);
            G[cl] = normalized(C * rig.ref_model_q[cl]);
            refresh_below(rig, pose, cl);
            G[cl] = normalized(math::quat_between(pos[bi] - pos[cl], aim - pos[cl]) * G[cl]);
            refresh_below(rig, pose, cl);
        }
    }

    // 4. Arms: the hands onto the grips, relative to the eye. The hand bones'
    // rotations are the seed's (the grips'); a two-handed grip overrides both
    // hands' targets.
    Vec3 target[2];
    bool arm[2];
    for (int s = 0; s < 2; s++) {
        out.ik[s] = false;
        out.hand_error[s] = 0.0f;
        out.swivel_ego_deg[s] = out.swivel_posed_deg[s] = 0.0f;
        out.swivel_from_ego[s] = false;
        out.arm_straight[s] = 0.0f;
        out.shoulder_from_eye[s] = {};
        out.arm_dir[s] = {};
        out.elbow_flex_deg[s] = 0.0f;
        out.collar_disp[s] = in.head.valid ? length(ego.collar_disp[s]) : 0.0f;
        arm[s] = in.grip[s].valid && in.grip[s].weight > 0.0f;
        if (!arm[s]) continue;
        const Vec3 wrist = grip_wrist_pos(rig, s, in.grip[s].rot, in.grip[s].pos);
        target[s] = out.eye + rotate(P, (wrist - in.hand_origin) * k);
    }
    auto arm_ik = [&](int s) {
        const float wgt = in.grip[s].weight;
        const int bi = bn.bicep[s], fo = bn.forearm[s], ha = bn.hand[s];
        const Vec3 S = pos[bi], E = pos[fo], H = pos[ha];
        // The reach diagnostics (docs/body_retarget.md "Log"): how straight
        // the target asks the arm to be, from where the shoulder sits.
        const Quat body = math::quat_yaw(-pelvis_yaw);
        out.arm_straight[s] = length(target[s] - S) / (rig.upper_len[s] + rig.lower_len[s]);
        out.shoulder_from_eye[s] = rotate(body, S - out.eye);
        if (!normalize(rotate(body, target[s] - S), &out.arm_dir[s], 1e-6f)) out.arm_dir[s] = {};
        // The pole: EgoPoser's elbow swivel in its own arm (its shoulder,
        // elbow and wrist joints) carried onto ours about our shoulder ->
        // target axis. The swivel is the arm's one free degree of freedom;
        // EgoPoser's elbow as a position (its upper arm hung from our
        // shoulder) depends on where its shoulder and wrist are against ours.
        // When its arm is about straight the swivel is undefined: that
        // position pole then.
        Vec3 pole = E;
        SwivelFrame fr;
        const bool frame = swivel_frame(S, target[s], arm_reference(pelvis_yaw), &fr);
        if (ego.elbow_ok[s]) {
            out.swivel_ego_deg[s] = ego.elbow_out_deg[s];
            if (frame) {
                pole = S + swivel_dir(fr, ego.elbow[s]) * rig.upper_len[s];
                out.swivel_from_ego[s] = true;
            }
        }
        Vec3 reached;
        const Vec3 E2 = two_bone_ik(S, E, H, target[s], pole, &reached);
        const Quat r1 = math::quat_between(E - S, E2 - S);
        const Vec3 H1 = S + rotate(r1, H - S);
        const Quat r2 = math::quat_between(H1 - E2, reached - E2);
        // Weighted: the IK rotations blend in with the grip's weight.
        G[bi] = normalized(math::slerp(G[bi], r1 * G[bi], wgt));
        G[fo] = normalized(math::slerp(G[fo], r2 * r1 * G[fo], wgt));
        // FK below the bicep; the hand keeps its target rotation.
        refresh_below(rig, pose, bi);
        out.ik[s] = true;
        out.hand_error[s] = length(pos[ha] - target[s]);
        Vec3 up_arm, fore;
        if (normalize(pos[fo] - pos[bi], &up_arm, 1e-6f) && normalize(pos[ha] - pos[fo], &fore, 1e-6f)) {
            out.elbow_flex_deg[s] = std::acos(std::fmax(-1.0f, std::fmin(1.0f, dot(up_arm, fore)))) * 180.0f / kPi;
        }
        float psi_posed = 0.0f;
        if (frame && swivel_angle(fr, S, pos[fo], 1e-4f, &psi_posed)) {
            out.swivel_posed_deg[s] = swivel_outward_deg(fr, psi_posed, pelvis_yaw, s);
        }
    };
    out.two_hand = false;
    out.two_hand_correction_deg = 0.0f;
    out.support_pull = 0.0f;
    const TwoHand &th = in.two_hand;
    const int mh = th.main == 0 ? 0 : 1, sh = 1 - mh;
    const float tw = th.weight < 0.0f ? 0.0f : th.weight > 1.0f ? 1.0f : th.weight;
    if (tw > 0.0f && arm[mh] && arm[sh]) {
        out.two_hand = true;
        // The main hand: the gun (its palm frame) turns about its grip, which
        // stays where the main grip alone puts it, until the grab point lies
        // on the line to the support hand's tracked palm (where its grip alone
        // puts its palm helper).
        const int ham = bn.hand[mh], pam = bn.palm[mh], has = bn.hand[sh], pas = bn.palm[sh];
        const Quat gun1 = normalized(G[ham] * rig.ref_q[pam]);
        const Vec3 grip = target[mh] + rotate(G[ham], rig.ref_t[pam]);
        const Vec3 support_palm = target[sh] + rotate(G[has], rig.ref_t[pas]);
        const Quat gun2 = two_hand_aim(gun1, th.grab, support_palm - grip);
        out.two_hand_correction_deg = angle_deg(gun2 * conj(gun1));
        const Quat gun = normalized(math::slerp(gun1, gun2, tw));
        G[ham] = normalized(gun * conj(rig.ref_q[pam]));
        target[mh] = grip - rotate(G[ham], rig.ref_t[pam]);
        refresh_below(rig, pose, ham);  // the palm and fingers under the new rotation
        arm_ik(mh);
        // The support hand: pinned to the grab point on the gun as posed.
        const Quat gun_posed = normalized(G[ham] * rig.ref_q[pam]);
        const Vec3 grip_posed = pos[ham] + rotate(G[ham], rig.ref_t[pam]);
        const Vec3 pin = grip_posed + rotate(gun_posed, th.grab);
        out.support_pull = length(pin - support_palm);
        const Quat hand_pin = normalized(gun_posed * support_palm_in_gun(sh) * conj(rig.ref_q[pas]));
        const Vec3 target_pin = pin - rotate(hand_pin, rig.ref_t[pas]);
        G[has] = normalized(math::slerp(G[has], hand_pin, tw));
        target[sh] = target[sh] + (target_pin - target[sh]) * tw;
        refresh_below(rig, pose, has);
        arm_ik(sh);
    } else {
        for (int s = 0; s < 2; s++) {
            if (!arm[s]) continue;
            // A held control: the palm helper onto the pin, the hand's rotation kept.
            const float pw = in.hand_pin[s].weight < 0.0f ? 0.0f : in.hand_pin[s].weight > 1.0f ? 1.0f : in.hand_pin[s].weight;
            if (pw > 0.0f) {
                const Vec3 pinned = in.hand_pin[s].palm - rotate(G[bn.hand[s]], rig.ref_t[bn.palm[s]]);
                target[s] = target[s] + (pinned - target[s]) * pw;
            }
            arm_ik(s);
        }
    }

    for (int s = 0; s < 2; s++) out.hand[s] = pos[bn.hand[s]];

    // 5. Locals. The Root's translation is locked (hkaBone lockTranslation:
    // the engine resets it to the reference, skeleton.md), so the Root stays on
    // its reference translation and its displacement goes into its children's
    // (Bone_Hips, Bone_Spine1: unlocked) local translations, in the Root's
    // frame. Model space comes out the same.
    const Quat rpq = normalized(in.root_parent_q);
    const Vec3 root_ref = in.root_parent_t + rotate(rpq, rig.ref_t[bn.root]);
    const Vec3 shift = rotate(conj(G[bn.root]), pos[bn.root] - root_ref);
    for (int b = bn.root; b < rig.bones; b++) {
        if (!rig.in_root[b]) continue;
        if (b == bn.root) {
            out.local_q[b] = normalized(conj(rpq) * G[b]);
            out.local_t[b] = rig.ref_t[b];
        } else {
            out.local_q[b] = normalized(conj(G[rig.parent[b]]) * G[b]);
            out.local_t[b] = rig.parent[b] == bn.root ? rig.ref_t[b] + shift : rig.ref_t[b];
        }
    }
}

} // namespace mc2vr::body_retarget
