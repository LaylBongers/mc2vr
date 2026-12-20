// The full-body retarget's math (vr/body_retarget.cpp, docs/full_body.md):
//   - always: the quaternion helpers and the analytic two-bone IK (reach,
//     bone lengths, bend side, clamping out of reach);
//   - with the real skeletons: the game skeleton from a carrier log with a
//     debug_skeleton_dump ("skel:" lines) and the SMPL-H rest joints from
//     data/egoposer/rest_joints.bin (both stay out of the repository):
//       a T-pose body puts every mapped game segment along SMPL's;
//       a body whose segments hang like the game's reference pose gives back
//         the reference locals;
//       consistency: a body with the character's own proportions (FK of the
//         game skeleton in a posture, read out as SMPL joints) comes back
//         unchanged, feet where they were;
//       mismatched proportions (the live case): the SMPL template's body in
//         standing, leaning, crouching and arms-raised postures at scales
//         0.9-1.15: eyes and head rotation exact, planted feet on the ground,
//         hands on reachable grips, bone lengths kept, the Root translation
//         at its reference, the spine fit's bend spread over the chain, the
//         knees bending like EgoPoser's.
//   wine build/win32/bin/mc2vr_body_retarget_test.exe [<carrier log> <data/egoposer>]
#include <cmath>
#include <cstdio>
#include <cstring>
#include <random>

#include "vr/body_retarget.hpp"
#include "vr/body_timing.hpp"

static int g_fail = 0;
#define CHECK(cond, ...)                                                          \
    do {                                                                          \
        if (!(cond)) {                                                            \
            g_fail++;                                                             \
            std::printf("FAIL %s:%d %s: ", __FILE__, __LINE__, #cond);            \
            std::printf(__VA_ARGS__);                                             \
            std::printf("\n");                                                    \
        }                                                                         \
    } while (0)

using namespace mc2vr;
using namespace mc2vr::body_retarget;
using math::conj;
using math::length;
using math::rotate;

static float qdist_deg(Quat a, Quat b)
{
    // |sin| of the half angle (accurate near 0, unlike acos of the dot).
    const Quat r = conj(a) * b;
    const double v = std::sqrt((double)r.x * r.x + (double)r.y * r.y + (double)r.z * r.z);
    return (float)(2.0 * std::asin(std::fmin(1.0, v)) * 57.29577951);
}

static Vec3 unit(Vec3 v)
{
    Vec3 u;
    math::normalize(v, &u);
    return u;
}

static void test_helpers()
{
    std::mt19937 rng(1);
    std::uniform_real_distribution<float> U(-1.0f, 1.0f);
    for (int i = 0; i < 1000; i++) {
        const Quat q = math::normalized({U(rng), U(rng), U(rng), U(rng)});
        const Quat r = math::quat_from_basis(rotate(q, {1, 0, 0}), rotate(q, {0, 1, 0}), rotate(q, {0, 0, 1}));
        CHECK(qdist_deg(q, r) < 0.05f, "basis round trip %.3f deg", qdist_deg(q, r));
        const Vec3 a = {U(rng), U(rng), U(rng)}, b = {U(rng), U(rng), U(rng)};
        const Vec3 ab = rotate(math::quat_between(a, b), unit(a));
        CHECK(length(ab - unit(b)) < 1e-4f, "between %.6f", length(ab - unit(b)));
        // yaw_onto_z takes a horizontal direction onto +Z; yaw_of(yaw) is itself.
        const Vec3 h = {U(rng), 0.0f, U(rng)};
        const Vec3 z = rotate(yaw_onto_z(h), unit(h));
        CHECK(std::fabs(z.z - 1.0f) < 1e-4f, "onto z (%.4f %.4f %.4f)", z.x, z.y, z.z);
        const Quat y = math::quat_yaw(U(rng) * 3.1f);
        CHECK(qdist_deg(yaw_of(y), y) < 0.05f, "yaw_of");
    }
    // An HMD looking down STAGE -Z level is the SMPL head facing -Z.
    CHECK(length(rotate(view_to_head(Quat{}), {0, 0, 1}) - Vec3{0, 0, -1}) < 1e-5f, "view_to_head");
}

static void test_ik()
{
    std::mt19937 rng(2);
    std::uniform_real_distribution<float> U(-1.0f, 1.0f);
    int n = 0;
    for (int i = 0; i < 20000; i++) {
        const Vec3 s = {U(rng), U(rng), U(rng)};
        const Vec3 e = s + Vec3{U(rng), U(rng), U(rng)} * 0.4f;
        const Vec3 h = e + Vec3{U(rng), U(rng), U(rng)} * 0.4f;
        const float a = length(e - s), b = length(h - e);
        if (a < 0.05f || b < 0.05f) continue;
        const Vec3 t = s + Vec3{U(rng), U(rng), U(rng)} * 0.6f;
        const Vec3 pole = s + Vec3{U(rng), U(rng), U(rng)};
        Vec3 reached;
        const Vec3 e2 = two_bone_ik(s, e, h, t, pole, &reached);
        CHECK(std::fabs(length(e2 - s) - a) < 1e-4f, "upper length %.6f vs %.6f", length(e2 - s), a);
        CHECK(std::fabs(length(reached - e2) - b) < 2e-4f, "lower length %.6f vs %.6f", length(reached - e2), b);
        const float d = length(t - s);
        if (d > std::fabs(a - b) + 1e-3f && d < a + b - 1e-3f) {
            CHECK(length(reached - t) < 1e-4f, "reach %.6f", length(reached - t));
            n++;
        } else {
            // Out of reach: on the shoulder-target line.
            const Vec3 u = unit(t - s);
            CHECK(length(math::reject(reached - s, u)) < 1e-4f, "clamped off the line");
        }
        // Bend side: the elbow lies on the pole's side of the shoulder-target line.
        const Vec3 u = unit(reached - s);
        const Vec3 pv = math::reject(pole - s, u), ev = math::reject(e2 - s, u);
        if (length(pv) > 1e-2f && length(ev) > 1e-3f) CHECK(math::dot(pv, ev) > 0.0f, "bend side");
    }
    std::printf("ik: %d reachable cases checked\n", n);
}

// ---- the real skeletons -----------------------------------------------------------------

static bool load_skeleton(const char *log, int16_t *parent, Vec3 *t, Quat *q, int *bones)
{
    FILE *f = std::fopen(log, "r");
    if (f == nullptr) return false;
    char line[1024];
    int cur = -1, count = 0;
    while (std::fgets(line, sizeof(line), f) != nullptr && count < kMaxBones) {
        const char *p;
        if ((p = std::strstr(line, "skel: bone ")) != nullptr) {
            int i, par;
            if (std::sscanf(p, "skel: bone %d parent %d", &i, &par) == 2) {
                if (i != count) break;  // a second character's dump: stop
                cur = i;
                parent[i] = (int16_t)par;
            }
        } else if (cur >= 0 && (p = std::strstr(line, "skel:   ref T(")) != nullptr) {
            float tx, ty, tz, qx, qy, qz, qw;
            if (std::sscanf(p, "skel:   ref T(%f %f %f) Q(%f %f %f %f)", &tx, &ty, &tz, &qx, &qy, &qz, &qw) == 7) {
                t[cur] = {tx, ty, tz};
                q[cur] = {qx, qy, qz, qw};
                count = cur + 1;
                cur = -1;
            }
        }
    }
    std::fclose(f);
    *bones = count;
    return count > 0;
}

// rest_joints.bin v2 (tools/egoposer_export.py): the joints, and the grip ->
// wrist mapping as row-major 3x3 matrices (*grip_m) and offsets.
static bool load_rest(const char *dir, SmplRest &rest, Vec3 *eye_mid, float grip_m[2][9])
{
    char path[512];
    std::snprintf(path, sizeof(path), "%s/rest_joints.bin", dir);
    FILE *f = std::fopen(path, "rb");
    if (f == nullptr) return false;
    unsigned char buf[480];
    uint32_t version = 0;
    const bool ok = std::fread(buf, 1, sizeof(buf), f) == sizeof(buf) && std::memcmp(buf, "MC2SMPLJ", 8) == 0 &&
                    (std::memcpy(&version, buf + 8, 4), version == 2);
    std::fclose(f);
    if (!ok) return false;
    std::memcpy(rest.parent, buf + 16, sizeof(rest.parent));
    for (int j = 0; j < kJoints; j++) {
        float v[3];
        std::memcpy(v, buf + 104 + j * 12, 12);
        rest.joint[j] = {v[0], v[1], v[2]};
    }
    float v[4];
    std::memcpy(v, buf + 368, 16);
    *eye_mid = {v[0], v[1], v[2]};
    rest.sole_y = v[3];
    std::memcpy(grip_m, buf + 384, 72);
    for (int h = 0; h < 2; h++) {
        const float *m = grip_m[h];
        rest.grip_rot[h] = math::quat_from_basis({m[0], m[3], m[6]}, {m[1], m[4], m[7]}, {m[2], m[5], m[8]});
        float o[3];
        std::memcpy(o, buf + 456 + 12 * h, 12);
        rest.grip_offset[h] = {o[0], o[1], o[2]};
    }
    return true;
}

// Model positions from locals (the Root's parent at identity), as the engine
// syncs model space.
static void fk(const Rig &rig, const Output &out, Quat *G, Vec3 *P)
{
    for (int b = 0; b < rig.bones; b++) {
        if (!rig.in_root[b]) continue;
        if (b == bone::kRoot) {
            G[b] = out.local_q[b];
            P[b] = out.local_t[b];
        } else {
            const int p = rig.parent[b];
            G[b] = math::normalized(G[p] * out.local_q[b]);
            P[b] = P[p] + rotate(G[p], out.local_t[b]);
        }
    }
}

// ---- postures and bodies -----------------------------------------------------------------

static Quat rx(float deg) { return math::normalized({std::sin(deg * 0.00872665f), 0, 0, std::cos(deg * 0.00872665f)}); }
static Quat ry(float deg) { return math::quat_yaw(deg * 0.0174533f); }
static Quat rz(float deg) { return math::normalized({0, 0, std::sin(deg * 0.00872665f), std::cos(deg * 0.00872665f)}); }

// SMPL local rotations (relative to the parent joint), the body facing model +Z.
struct Posture {
    const char *name;
    Quat local[kJoints];
};

static Posture posture(int which)
{
    Posture p{};
    for (Quat &q : p.local) q = Quat{};
    // Arms hanging, elbows a little bent; knees slightly flexed.
    p.local[16] = rz(-65);
    p.local[17] = rz(65);
    p.local[18] = ry(-20);
    p.local[19] = ry(20);
    p.local[1] = p.local[2] = rx(-4);
    p.local[4] = p.local[5] = rx(8);
    p.local[7] = p.local[8] = rx(-4);
    switch (which) {
    case 0:
        p.name = "standing";
        p.local[15] = ry(15) * rx(10);
        break;
    case 1:
        p.name = "leaning";
        p.local[0] = rx(8);
        p.local[1] = p.local[2] = rx(-12);
        p.local[3] = p.local[6] = p.local[9] = rx(8);
        p.local[12] = rx(6);
        p.local[15] = rx(-20);
        break;
    case 2:
        p.name = "crouch";
        p.local[0] = rx(10);
        p.local[1] = p.local[2] = rx(-40);
        p.local[4] = p.local[5] = rx(60);
        p.local[7] = p.local[8] = rx(-30);
        p.local[3] = rx(8);
        p.local[15] = rx(-15);
        break;
    case 4:
        p.name = "shrug";
        p.local[13] = rz(20);   // left collar up (its segment along +x)
        p.local[14] = rz(-20);  // right collar up (along -x)
        break;
    default:
        p.name = "arms raised";
        p.local[3] = rx(-4);
        p.local[16] = ry(-75) * rz(25);
        p.local[17] = ry(75) * rz(-25);
        p.local[18] = ry(-50);
        p.local[19] = ry(50);
        p.local[15] = rx(15);
        break;
    }
    return p;
}

// Global rotations (model, facing +Z) of a posture, parents first.
static void globals(const Posture &p, const int32_t *parent, Quat *R)
{
    for (int j = 0; j < kJoints; j++) {
        R[j] = parent[j] < 0 ? p.local[j] : math::normalized(R[parent[j]] * p.local[j]);
    }
}

// The tracked inputs from a body given in model space (joint positions and
// rotations, the eye midpoint), the player metric being model / k: STAGE =
// P⁻¹ · (model − T) / k for a horizontal offset T.
static void inputs_from(const Rig &rig, const Quat *Rm, const Vec3 *pm, Vec3 eye_m, Quat P, Vec3 T, float k, float ts,
                        Inputs &in)
{
    auto stage = [&](Vec3 m) { return rotate(conj(P), (m - T) * (1.0f / k)); };
    in.placement = P;
    in.scale = k;
    in.template_scale = ts;
    for (int j = 0; j < kJoints; j++) {
        in.joint_rot[j] = math::normalized(conj(P) * Rm[j]);
        in.joint_pos[j] = stage(pm[j]);
    }
    in.head.valid = true;
    in.head.rot = math::normalized(in.joint_rot[kJointHead] * Quat{0, -1, 0, 0});  // view_to_head⁻¹
    in.head.pos = stage(eye_m);
    in.eye_target = eye_m;
    in.hand_origin = in.head.pos;
    for (int s = 0; s < 2; s++) {
        const Quat wr = in.joint_rot[kJointWrist[s]];
        in.grip[s].valid = true;
        in.grip[s].weight = 1.0f;
        in.grip[s].rot = math::normalized(wr * conj(rig.grip_rot[s]));
        in.grip[s].pos = in.joint_pos[kJointWrist[s]] - rotate(wr, rig.grip_offset[s]);
    }
    in.root_parent_q = {};
    in.root_parent_t = {};
    in.world_q = {};
    in.world_t = {};
    in.dt = 0.0f;
    in.body_grid = 0;
    for (int s = 0; s < 2; s++) in.stance_ankle[s] = in.joint_pos[kJointAnkle[s]];
}

// One stateless solve: a fresh planting state (the feet EgoPoser has on its
// floor plant where they are).
static void solve_once(const Rig &rig, const Inputs &in, Output &out)
{
    static Plant plant;
    plant.reset();
    solve(rig, in, plant, out);
}

// The seeded character pose of global rotations Rm (model, P = I) with the
// head on Rm[15], FK'd from the Root at the origin.
static void character_fk(const Rig &rig, const Quat *Rm, Quat *G, Vec3 *X)
{
    for (int b = bone::kRoot; b < rig.bones; b++) {
        if (!rig.in_root[b]) continue;
        const int j = rig.joint_of[b];
        G[b] = j >= 0 ? math::normalized(Rm[j] * rig.align[j]) : math::normalized(G[rig.parent[b]] * rig.ref_q[b]);
        X[b] = b == bone::kRoot ? Vec3{} : X[rig.parent[b]] + rotate(G[rig.parent[b]], rig.ref_t[b]);
    }
}

// Checks common to both scenarios on the solved, FK'd pose.
struct Worst {
    float eye = 0, head_rot = 0, hand = 0, hand_rot = 0, bone_len = 0, root_t = 0, shift = 0;
    void update(const Rig &rig, const Inputs &in, const Output &out, const Quat *G, const Vec3 *X)
    {
        const Vec3 eye = (X[bone::kEyeL] + X[bone::kEyeR]) * 0.5f;
        this->eye = std::fmax(this->eye, length(eye - in.eye_target));
        CHECK(std::fabs(length(eye - in.eye_target) - out.eye_error) < 1e-4f, "reported eye error");
        const Quat head_want = math::normalized(in.placement * view_to_head(in.head.rot) * rig.align[kJointHead]);
        head_rot = std::fmax(head_rot, qdist_deg(G[bone::kHead], head_want));
        for (int s = 0; s < 2; s++) {
            const Quat wr = grip_wrist_rot(rig, s, in.grip[s].rot);
            const Vec3 wrist = grip_wrist_pos(rig, s, in.grip[s].rot, in.grip[s].pos);
            const Vec3 target = out.eye + rotate(in.placement, (wrist - in.hand_origin) * in.scale);
            const float reach = rig.upper_len[s] + rig.lower_len[s];
            if (length(target - X[bone::kBicep[s]]) < reach - 1e-3f) {
                hand = std::fmax(hand, length(X[bone::kHand[s]] - target));
            }
            const Quat want = math::normalized(in.placement * wr * rig.align[kJointWrist[s]]);
            hand_rot = std::fmax(hand_rot, qdist_deg(G[bone::kHand[s]], want));
        }
        // Bone lengths: every local translation is the reference one, except
        // Bone_Hips' and Bone_Spine1's, which carry the same Root shift.
        for (int b = bone::kRoot + 1; b < rig.bones; b++) {
            if (!rig.in_root[b] || b == bone::kHips || b == bone::kSpine1) continue;
            bone_len = std::fmax(bone_len, math::length(out.local_t[b] - rig.ref_t[b]));
        }
        shift = std::fmax(shift, math::length((out.local_t[bone::kHips] - rig.ref_t[bone::kHips]) -
                                              (out.local_t[bone::kSpine1] - rig.ref_t[bone::kSpine1])));
        root_t = std::fmax(root_t, math::length(out.local_t[bone::kRoot] - rig.ref_t[bone::kRoot]));
    }
    void check(const char *what) const
    {
        CHECK(eye < 1e-3f, "%s: eye %.6f m", what, eye);
        CHECK(head_rot < 0.05f, "%s: head rotation %.3f deg", what, head_rot);
        CHECK(hand < 1e-3f, "%s: hand %.6f m", what, hand);
        CHECK(hand_rot < 0.05f, "%s: hand rotation %.3f deg", what, hand_rot);
        CHECK(bone_len < 1e-6f, "%s: a bone length changed by %.2e m", what, bone_len);
        CHECK(shift < 1e-5f, "%s: Hips and Spine1 shifts differ by %.2e m", what, shift);
        CHECK(root_t < 1e-6f, "%s: Root translation off its reference by %.2e m", what, root_t);
        std::printf("rig: %s: eye %.2e m, head rot %.3f deg, hand %.2e m, hand rot %.3f deg, lengths %.1e m, "
                    "Root t %.1e m\n", what, eye, head_rot, hand, hand_rot, bone_len, root_t);
    }
};

static const float kScales[] = {0.9f, 1.0f, 1.078f, 1.15f};

// A body in the character's own proportions: the solve gives it back.
static void test_consistency(const Skeleton &sk, const SmplRest &template_rest, const Rig &template_rig)
{
    // Its rest: the template's, with the character's rest ankle heights (a
    // body with the character's proportions has the character's ankles).
    SmplRest rest = template_rest;
    rest.sole_y = rest.joint[kJointAnkle[0]].y - template_rig.ankle_h[0];
    rest.joint[kJointAnkle[1]].y = rest.sole_y + template_rig.ankle_h[1];
    static Rig rig;
    const char *why = "";
    CHECK(init(sk, rest, rig, &why), "consistency init: %s", why);
    if (!rig.ok) return;
    static Inputs in;
    static Output out;
    static Quat Gc[kMaxBones], G[kMaxBones];
    static Vec3 Xc[kMaxBones], X[kMaxBones];
    std::mt19937 rng(5);
    std::uniform_real_distribution<float> U(-1.0f, 1.0f);
    Worst w;
    float worst_q = 0, worst_foot = 0, worst_pelvis = 0, worst_bend = 0;
    for (int which = 0; which < 5; which++) {
        const Posture pz = posture(which);
        Quat Rm[kJoints];
        globals(pz, rest.parent, Rm);
        character_fk(rig, Rm, Gc, Xc);
        // Planted: the lower ankle at its rest height.
        const float lift = std::fmin(Xc[bone::kFoot[0]].y - rig.ankle_h[0], Xc[bone::kFoot[1]].y - rig.ankle_h[1]);
        for (const float k : kScales) {
            const Quat P = math::quat_yaw(U(rng) * 3.1f);
            const Vec3 T = {0.3f * U(rng), 0.0f, 0.3f * U(rng)};
            const Vec3 off = T + Vec3{0.2f * U(rng), -lift, 0.2f * U(rng)};
            Vec3 pm[kJoints];
            for (int j = 0; j < kJoints; j++) pm[j] = Xc[kJointToBone[j]] + off;
            const Vec3 eye = (Xc[bone::kEyeL] + Xc[bone::kEyeR]) * 0.5f + off;
            inputs_from(rig, Rm, pm, eye, P, T, k, k, in);  // consistent: template scale = k
            solve_once(rig, in, out);
            fk(rig, out, G, X);
            w.update(rig, in, out, G, X);
            // A foot under the planting threshold above the ground (the
            // character's legs differ by up to 9 mm in the crouch) is planted
            // on it: that leg is re-solved, the rest is unchanged.
            bool snapped[2];
            for (int s = 0; s < 2; s++) {
                Vec3 want = Xc[bone::kFoot[s]] + off;
                snapped[s] = out.foot_mode[s] == FootMode::kPlanted && std::fabs(want.y - rig.ankle_h[s]) > 1e-4f;
                if (out.foot_mode[s] == FootMode::kPlanted) want.y = rig.ankle_h[s];
                worst_foot = std::fmax(worst_foot, length(X[bone::kFoot[s]] - want));
            }
            for (int b = bone::kRoot; b < rig.bones; b++) {
                if (!rig.in_root[b]) continue;
                int top = b;
                while (top > bone::kHips && rig.parent[top] != bone::kHips) top = rig.parent[top];
                if ((top == bone::kThigh[0] && snapped[0]) || (top == bone::kThigh[1] && snapped[1])) continue;
                worst_q = std::fmax(worst_q, qdist_deg(G[b], Gc[b]));
            }
            worst_pelvis = std::fmax(worst_pelvis, out.pelvis_offset);
            for (float d : out.spine_bend_deg) worst_bend = std::fmax(worst_bend, d);
        }
    }
    w.check("consistency");
    CHECK(worst_q < 0.05f, "consistency: a rotation changed by %.3f deg", worst_q);
    CHECK(worst_foot < 1e-3f, "consistency: a foot moved by %.2e m", worst_foot);
    std::printf("rig: consistency: worst rotation change %.4f deg, foot move %.2e m, pelvis offset %.2e m, spine bend "
                "%.4f deg\n", worst_q, worst_foot, worst_pelvis, worst_bend);
}

// The SMPL template's body (the live case's proportions).
static void test_mismatch(const Rig &rig, const SmplRest &rest, Vec3 eye_mid)
{
    static Inputs in;
    static Output out;
    static Quat G[kMaxBones];
    static Vec3 X[kMaxBones];
    const float char_eye = 0.5f * (rig.ref_model_t[bone::kEyeL].y + rig.ref_model_t[bone::kEyeR].y);
    const float tmpl_eye = eye_mid.y - rest.sole_y;
    std::mt19937 rng(7);
    std::uniform_real_distribution<float> U(-1.0f, 1.0f);
    Worst w;
    for (int which = 0; which < 5; which++) {
        const Posture pz = posture(which);
        Quat Rm[kJoints];
        globals(pz, rest.parent, Rm);
        // Template FK (template metric, pelvis at the origin), planted: the
        // lower ankle at the template's rest ankle height above the soles.
        Vec3 pt[kJoints];
        for (int j = 0; j < kJoints; j++) {
            const int pj = rest.parent[j];
            pt[j] = pj < 0 ? Vec3{} : pt[pj] + rotate(Rm[pj], rest.joint[j] - rest.joint[pj]);
        }
        const float lift = std::fmin(pt[7].y - rig.smpl_ankle_h[0], pt[8].y - rig.smpl_ankle_h[1]);
        float foot_worst = 0, pelvis_max = 0, bend_share_max = 0;
        double eye_clav = 0, eye_bicep = 0, elev_err = 0;
        float bend_mean[kSpineJoints + 1] = {};
        int unreachable = 0, cases = 0;
        for (const float k : kScales) {
            // The server's template scale for this player: template eye / player eye.
            const float ts = tmpl_eye * k / char_eye;
            for (int rep = 0; rep < 3; rep++) {
                const Quat P = math::quat_yaw(U(rng) * 3.1f);
                const Vec3 T = {0.3f * U(rng), 0.0f, 0.3f * U(rng)};
                // Player metric = template / ts; model = player · k (+ T, the room offset).
                const float m = k / ts;
                const Vec3 room = {0.5f * U(rng), 0.0f, 0.5f * U(rng)};
                Vec3 pm[kJoints];
                for (int j = 0; j < kJoints; j++) pm[j] = (pt[j] - Vec3{0, lift, 0}) * m + room + T;
                const Vec3 eye_t = pt[kJointHead] + rotate(Rm[kJointHead], eye_mid - rest.joint[kJointHead]);
                const Vec3 eye = (eye_t - Vec3{0, lift, 0}) * m + room + T;
                inputs_from(rig, Rm, pm, eye, P, T, k, ts, in);
                // The engine grounds the skeleton below the character's origin
                // (-0.06 m live): heights are measured from that ground.
                const float ground = -0.1f + 0.15f * (0.5f + 0.5f * U(rng));
                in.ground_y = ground;
                in.eye_target.y += ground;
                solve_once(rig, in, out);
                fk(rig, out, G, X);
                w.update(rig, in, out, G, X);
                cases++;
                {
                    // Shoulder heights below the eyes, and the collar's
                    // elevation: SMPL's (collar -> shoulder joint) against the
                    // character's (Shoulder -> Bicep), both in model space.
                    const Vec3 eye = (X[bone::kEyeL] + X[bone::kEyeR]) * 0.5f;
                    for (int s2 = 0; s2 < 2; s2++) {
                        eye_clav += eye.y - X[bone::kShoulder[s2]].y;
                        eye_bicep += eye.y - X[bone::kBicep[s2]].y;
                        const Vec3 gs = unit(X[bone::kBicep[s2]] - X[bone::kShoulder[s2]]);
                        const Vec3 ss = unit(pm[16 + s2] - pm[13 + s2]);
                        const Vec3 gsr = unit(rig.ref_model_t[bone::kBicep[s2]] - rig.ref_model_t[bone::kShoulder[s2]]);
                        const Vec3 ssr = unit(rest.joint[16 + s2] - rest.joint[13 + s2]);
                        // Elevation change from rest, degrees (in the body's frame: model y is up for both).
                        const float g_el = (std::asin(gs.y) - std::asin(gsr.y)) * 57.29578f;
                        const float s_el = (std::asin(ss.y) - std::asin(ssr.y)) * 57.29578f;
                        elev_err = std::fmax(elev_err, std::fabs(g_el - s_el));
                    }
                }
                for (int s = 0; s < 2; s++) {
                    // The target height: the rest ankle + EgoPoser's lift above
                    // its lower foot (a swinging foot); planted (a lift under
                    // the planting threshold): the rest ankle on the ground.
                    const float lift_player = (pt[kJointAnkle[s]].y - lift - rig.smpl_ankle_h[s]) / ts;
                    const bool planted = out.foot_mode[s] == FootMode::kPlanted;
                    CHECK(planted == (lift_player < 0.015f), "%s: foot %d planted %d with lift %.4f m", pz.name, s,
                          (int)planted, lift_player);
                    const float want_y = ground + rig.ankle_h[s] + (planted ? 0.0f : lift_player * k);
                    CHECK(std::fabs(out.foot_target[s].y - want_y) < 1e-4f, "%s: foot %d target at %.4f m, want %.4f m",
                          pz.name, s, out.foot_target[s].y, want_y);
                    const float e = length(X[bone::kFoot[s]] - out.foot_target[s]);
                    CHECK(std::fabs(e - out.foot_error[s]) < 1e-4f, "reported foot error");
                    if (out.foot_reach[s]) {
                        foot_worst = std::fmax(foot_worst, e);
                    } else {
                        unreachable++;
                    }
                    // The knee bends like EgoPoser's: flexed about its hinge,
                    // and off the hip–ankle line to the same side.
                    const Vec3 hip = X[bone::kThigh[s]], knee = X[bone::kShin[s]], ankle = X[bone::kFoot[s]];
                    // The hinge as the solved leg carries it (its swing onto the target).
                    const Quat knee_frame = G[bone::kShin[s]] * conj(rig.align[kJointKnee[s]]);
                    const Vec3 hinge = rotate(knee_frame, {1, 0, 0});
                    // (A straight leg, 1e-4 m² ~ 0.04°, passes.)
                    CHECK(math::dot(math::cross(knee - hip, ankle - knee), hinge) > -1e-4f, "%s: knee %d hyperextended",
                          pz.name, s);
                    const Vec3 ego_off = math::reject(pt[kJointKnee[s]] - pt[1 + s], unit(pt[kJointAnkle[s]] - pt[1 + s]));
                    const Vec3 our_off = math::reject(knee - hip, unit(ankle - hip));
                    if (length(ego_off) > 0.01f) {
                        CHECK(math::dot(ego_off, our_off) > 0.0f, "%s: knee %d bends the other way", pz.name, s);
                    }
                }
                pelvis_max = std::fmax(pelvis_max, out.pelvis_offset);
                float total = 0, top = 0;
                for (int c = 0; c <= kSpineJoints; c++) {
                    total += out.spine_bend_deg[c];
                    top = std::fmax(top, out.spine_bend_deg[c]);
                    bend_mean[c] += out.spine_bend_deg[c];
                }
                if (total > 0.5f) bend_share_max = std::fmax(bend_share_max, top / total);
            }
        }
        CHECK(foot_worst < 5e-3f, "%s: reachable foot off its target by %.4f m", pz.name, foot_worst);
        {
            const Vec3 eye_r = (rig.ref_model_t[bone::kEyeL] + rig.ref_model_t[bone::kEyeR]) * 0.5f;
            const float rc = eye_r.y - rig.ref_model_t[bone::kShoulder[0]].y, rb = eye_r.y - rig.ref_model_t[bone::kBicep[0]].y;
            std::printf("rig: shoulders %-11s: below the eyes clavicle %.3f m (rest %.3f), upper arm %.3f m (rest %.3f); "
                        "collar elevation change, character vs EgoPoser, worst diff %.1f deg\n",
                        pz.name, eye_clav / (2 * cases), rc, eye_bicep / (2 * cases), rb, elev_err);
        }
        // A pure shear with both ends' rotations fixed (pelvis by EgoPoser,
        // head by the HMD) bends the chain one way at the bottom and back at
        // the top; a rigid swing of the chain would put exactly half of it at
        // Spine1 and half at the head joint, a single joint taking it all is
        // the CCD failure. No joint may take the majority.
        CHECK(bend_share_max < 0.5f, "%s: one spine joint takes %.0f%% of the bend", pz.name, bend_share_max * 100.0f);
        std::printf("rig: mismatch %-11s: foot err (reachable) %.2e m, unreachable %d of %d, pelvis off EgoPoser's "
                    "max %.3f m, spine bend mean deg S1 %.2f S2 %.2f Ch %.2f N %.2f H %.2f, largest share %.0f%%\n",
                    pz.name, foot_worst, unreachable, cases * 2, pelvis_max, bend_mean[0] / cases,
                    bend_mean[1] / cases, bend_mean[2] / cases, bend_mean[3] / cases, bend_mean[4] / cases,
                    bend_share_max * 100.0f);
    }
    w.check("mismatch");

    // Out of reach: the eyes 6 cm above what EgoPoser's standing body allows.
    // The head stays exact; the spine straightens at most; the legs point
    // straight at their targets and the gap is reported.
    {
        const Posture pz = posture(0);
        Quat Rm[kJoints];
        globals(pz, rest.parent, Rm);
        Vec3 pt[kJoints];
        for (int j = 0; j < kJoints; j++) {
            const int pj = rest.parent[j];
            pt[j] = pj < 0 ? Vec3{} : pt[pj] + rotate(Rm[pj], rest.joint[j] - rest.joint[pj]);
        }
        const float lift = std::fmin(pt[7].y - rig.smpl_ankle_h[0], pt[8].y - rig.smpl_ankle_h[1]);
        const float k = 1.078f, ts = tmpl_eye * k / char_eye, m = k / ts;
        Vec3 pm[kJoints];
        for (int j = 0; j < kJoints; j++) pm[j] = (pt[j] - Vec3{0, lift, 0}) * m;
        const Vec3 eye_t = pt[kJointHead] + rotate(Rm[kJointHead], eye_mid - rest.joint[kJointHead]);
        const Vec3 eye = (eye_t - Vec3{0, lift, 0}) * m + Vec3{0, 0.06f, 0};
        inputs_from(rig, Rm, pm, eye, Quat{}, Vec3{}, k, ts, in);
        solve_once(rig, in, out);
        fk(rig, out, G, X);
        const Vec3 xe = (X[bone::kEyeL] + X[bone::kEyeR]) * 0.5f;
        CHECK(length(xe - in.eye_target) < 1e-3f, "out of reach: eye %.6f m", length(xe - in.eye_target));
        for (int s = 0; s < 2; s++) {
            CHECK(!out.foot_reach[s], "out of reach: foot %d reported reachable", s);
            // Straight toward the target: hip, ankle and target in line.
            const Vec3 hip = X[bone::kThigh[s]], ankle = X[bone::kFoot[s]];
            const float off_line = length(math::reject(ankle - hip, unit(out.foot_target[s] - hip)));
            CHECK(off_line < 1e-4f, "out of reach: foot %d off the hip-target line by %.5f m", s, off_line);
        }
        std::printf("rig: out of reach (eyes +6 cm): eye %.2e m, foot gap L %.3f R %.3f m\n",
                    length(xe - in.eye_target), out.foot_error[0], out.foot_error[1]);
    }
}

// Foot planting over frame sequences (vr/foot_plant.cpp): the template's
// standing body at k 1.078, the engine's ground (-0.06), facing yawed.
static void test_planting(const Rig &rig, const SmplRest &rest, Vec3 eye_mid)
{
    static Inputs in;
    static Output out;
    static Quat G[kMaxBones];
    static Vec3 X[kMaxBones];
    static Plant plant;
    const float char_eye = 0.5f * (rig.ref_model_t[bone::kEyeL].y + rig.ref_model_t[bone::kEyeR].y);
    const float tmpl_eye = eye_mid.y - rest.sole_y;
    const float k = 1.078f, ts = tmpl_eye * k / char_eye, m = k / ts;
    const float ground = -0.06f;
    const Posture pz = posture(0);
    Quat Rm[kJoints];
    globals(pz, rest.parent, Rm);
    Vec3 pt[kJoints];
    for (int j = 0; j < kJoints; j++) {
        const int pj = rest.parent[j];
        pt[j] = pj < 0 ? Vec3{} : pt[pj] + rotate(Rm[pj], rest.joint[j] - rest.joint[pj]);
    }
    const float lift = std::fmin(pt[7].y - rig.smpl_ankle_h[0], pt[8].y - rig.smpl_ankle_h[1]);
    Vec3 pm[kJoints];
    for (int j = 0; j < kJoints; j++) pm[j] = (pt[j] - Vec3{0, lift, 0}) * m;
    const Vec3 eye_t = pt[kJointHead] + rotate(Rm[kJointHead], eye_mid - rest.joint[kJointHead]);
    const Vec3 eye = (eye_t - Vec3{0, lift, 0}) * m;
    const Quat P = math::quat_yaw(0.7f);
    const Vec3 fwd = rotate(conj(P), {0, 0, 1});  // the body's forward in STAGE
    int64_t grid = 100;
    const float leg = rig.thigh_len[0] + rig.shin_len[0];
    // One frame: EgoPoser's standing body edited in STAGE (player metres), the
    // character at world (wq, wt).
    auto frame = [&](auto &&edit, Quat wq, Vec3 wt) {
        inputs_from(rig, Rm, pm, eye, P, Vec3{}, k, ts, in);
        in.ground_y = ground;
        in.eye_target.y += ground;
        edit(in);
        for (int s = 0; s < 2; s++) in.stance_ankle[s] = in.joint_pos[kJointAnkle[s]];
        in.dt = 1.0f / 60.0f;
        in.body_grid = grid++;
        in.world_q = wq;
        in.world_t = wt;
        solve(rig, in, plant, out);
        fk(rig, out, G, X);
    };
    auto world_ankle = [&](int s) { return in.world_t + rotate(in.world_q, X[bone::kFoot[s]]); };
    auto flat_dist = [](Vec3 a, Vec3 b) { return std::sqrt((a.x - b.x) * (a.x - b.x) + (a.z - b.z) * (a.z - b.z)); };
    const auto none = [](Inputs &) {};

    // a. EgoPoser's feet 5-10 cm above its floor (its bias): planted on the ground exactly.
    for (const float bias : {0.05f, 0.075f, 0.10f}) {
        plant.reset();
        float worst_y = 0, worst_err = 0;
        bool all_planted = true;
        for (int i = 0; i < 90; i++) {
            frame([&](Inputs &x) {
                for (int j : {7, 8, 10, 11}) x.joint_pos[j].y += bias + 0.002f * std::sin(0.37f * (float)(i + j));
            }, Quat{}, Vec3{});
            for (int s = 0; s < 2; s++) {
                all_planted = all_planted && out.foot_mode[s] == FootMode::kPlanted;
                worst_y = std::fmax(worst_y, std::fabs(X[bone::kFoot[s]].y - (ground + rig.ankle_h[s])));
                worst_err = std::fmax(worst_err, out.foot_error[s]);
            }
        }
        CHECK(all_planted, "plant bias %.3f: a foot left the plant", bias);
        CHECK(worst_y < 1e-4f && worst_err < 1e-4f, "plant bias %.3f: ankle %.2e m off the ground, error %.2e m", bias,
              worst_y, worst_err);
        std::printf("plant: EgoPoser feet +%.1f cm: planted, ankles %.1e m from the ground (the lift mapping put them "
                    "%.1f cm up), contact height %.3f m\n",
                    bias * 100, worst_y, bias * k * 100, out.contact);
    }

    // b. EgoPoser's pelvis sways 4 cm (its head -> pelvis -> ankle relation
    //    changes): the planted feet stay where they are in the world.
    {
        plant.reset();
        Vec3 first[2];
        float worst = 0, slide = 0;
        bool all_planted = true;
        for (int i = 0; i < 120; i++) {
            const float a = 6.2831853f * (float)i / 120.0f;
            frame([&](Inputs &x) { x.joint_pos[0] = x.joint_pos[0] + Vec3{0.04f * std::sin(a), 0, 0.03f * std::sin(2 * a)}; },
                  Quat{}, Vec3{});
            for (int s = 0; s < 2; s++) {
                if (i == 0) first[s] = world_ankle(s);
                worst = std::fmax(worst, length(world_ankle(s) - first[s]));
                slide = std::fmax(slide, out.slide[s]);
                all_planted = all_planted && out.foot_mode[s] == FootMode::kPlanted;
            }
        }
        CHECK(all_planted && worst < 1e-4f && slide < 1e-4f, "plant sway: planted %d, ankles moved %.2e m, slide %.2e m",
              (int)all_planted, worst, slide);
        std::printf("plant: pelvis sway 4 cm: feet planted, moved %.1e m in the world (slide %.1e m)\n", worst, slide);
    }

    // c. A step: EgoPoser lifts the left foot 10 cm and puts it down 30 cm
    //    forward over 0.5 s. It releases, swings and re-plants there; the
    //    right foot stays.
    {
        plant.reset();
        Vec3 start[2];
        bool swung = false, right_still = true;
        float right_moved = 0, slide = 0;
        auto step_edit = [&](float u) {
            return [&, u](Inputs &x) {
                const float e = u * u * (3.0f - 2.0f * u);
                const Vec3 off = fwd * (0.30f * e) + Vec3{0, 0.10f * std::sin(3.14159265f * u), 0};
                x.joint_pos[7] = x.joint_pos[7] + off;
                x.joint_pos[10] = x.joint_pos[10] + off;
            };
        };
        for (int i = 0; i < 100; i++) {
            const float u = i < 30 ? 0.0f : std::fmin(1.0f, (float)(i - 30) / 30.0f);
            frame(step_edit(u), Quat{}, Vec3{});
            if (i == 0) {
                start[0] = world_ankle(0);
                start[1] = world_ankle(1);
            }
            swung = swung || out.foot_mode[0] == FootMode::kSwing;
            right_still = right_still && out.foot_mode[1] == FootMode::kPlanted;
            right_moved = std::fmax(right_moved, length(world_ankle(1) - start[1]));
            slide = std::fmax(slide, std::fmax(out.slide[0], out.slide[1]));
        }
        // Horizontally (with the head kept at standing height a long step can
        // be out of the straight leg's reach: then the gap is reported).
        const Vec3 want = start[0] + rotate(P, fwd) * (0.30f * k);
        const float miss = flat_dist(world_ankle(0), want);
        CHECK(!out.foot_reach[0] || out.foot_error[0] < 1e-4f, "plant step: reachable, %.2e m off", out.foot_error[0]);
        CHECK(swung && out.foot_mode[0] == FootMode::kPlanted, "plant step: swung %d, left mode %d at the end", (int)swung,
              (int)out.foot_mode[0]);
        CHECK(miss < 0.01f, "plant step: re-planted %.4f m from EgoPoser's landing", miss);
        CHECK(right_still && right_moved < 1e-4f, "plant step: right foot planted %d, moved %.2e m", (int)right_still,
              right_moved);
        CHECK(slide < 1e-4f, "plant step: slide %.2e m", slide);
        std::printf("plant: 30 cm step: released, swung, re-planted %.1f mm (horizontally) from EgoPoser's landing, "
                    "%.1f cm above the ground (%s); the other foot moved %.1e m\n",
                    miss * 1000, (X[bone::kFoot[0]].y - (ground + rig.ankle_h[0])) * 100,
                    out.foot_reach[0] ? "reachable" : "out of the straight leg's reach", right_moved);
    }

    // d. The character moves through the world (stick locomotion, EgoPoser
    //    standing): the planted feet hold their places until the leg can't
    //    keep them (out of reach, or lagging by the stride), then step and
    //    keep up. (Both feet may step at once: they reach their limits
    //    together; alternating steps need the gait layer's step timing.)
    for (const float speed : {0.3f, 0.6f}) {
        plant.reset();
        const Quat wq = math::quat_yaw(0.3f);
        int steps[2] = {};
        bool both = false;
        float slide = 0, lag_end = 0;
        Vec3 first[2];
        float held_until = 0;  // seconds before the first step
        bool stepped_yet = false;
        for (int i = 0; i < 240; i++) {
            const float t = (float)i / 60.0f;
            frame(none, wq, Vec3{speed * t, 0.0f, 0.0f});
            for (int s = 0; s < 2; s++) {
                if (i == 0) first[s] = world_ankle(s);
                if (out.stepped[s]) {
                    steps[s]++;
                    if (!stepped_yet) held_until = t;
                    stepped_yet = true;
                }
                if (!stepped_yet) CHECK(length(world_ankle(s) - first[s]) < 1e-4f, "plant move: foot %d slid before stepping", s);
                slide = std::fmax(slide, out.slide[s]);
            }
            both = both || (out.foot_mode[0] == FootMode::kStep && out.foot_mode[1] == FootMode::kStep);
        }
        for (int s = 0; s < 2; s++) {
            // How far the foot lags EgoPoser's place for it (its swing target).
            const Vec3 x = X[bone::kFoot[s]];
            const Vec3 rel = rotate(P, (in.joint_pos[kJointAnkle[s]] - in.joint_pos[kJointPelvis]) * k);
            // The placed Root (its displacement is written into its children).
            const Vec3 root = X[bone::kSpine1] - rotate(G[bone::kRoot], rig.ref_t[bone::kSpine1]);
            lag_end = std::fmax(lag_end, flat_dist(x, root + rel));
        }
        CHECK(steps[0] >= 2 && steps[1] >= 2, "plant move: steps L %d R %d", steps[0], steps[1]);
        CHECK(slide < 1e-4f, "plant move %.1f: slide %.2e m", speed, slide);
        CHECK(lag_end <= 0.4f * leg + speed * 0.35f + 1e-3f, "plant move %.1f: a foot lags %.3f m", speed, lag_end);
        std::printf("plant: character at %.1f m/s: held %.2f s, then steps L %d R %d, %s, slide %.1e m, lag at the end "
                    "%.3f m (stride %.2f m)\n",
                    speed, held_until, steps[0], steps[1], both ? "sometimes both at once" : "never both at once",
                    slide, lag_end, 0.4f * leg);
    }
}

// The hand targets' timing (vr/body_timing.hpp HandLatch): the frame's
// located controller poses differ from the 60 Hz sample's (the hands moved 6 cm
// and turned 12 deg since the grid point); the arm IK must land the hands on
// the located ones, and keep them through a frame whose grips are invalid.
static void test_hand_timing(const Rig &rig, const SmplRest &rest, Vec3 eye_mid)
{
    static Inputs in;
    static Output out;
    static Quat G[kMaxBones];
    static Vec3 X[kMaxBones];
    const float char_eye = 0.5f * (rig.ref_model_t[bone::kEyeL].y + rig.ref_model_t[bone::kEyeR].y);
    const float tmpl_eye = eye_mid.y - rest.sole_y;
    const float k = 1.0f, ts = tmpl_eye * k / char_eye, m = k / ts;
    const Posture pz = posture(0);
    Quat Rm[kJoints];
    globals(pz, rest.parent, Rm);
    Vec3 pm[kJoints];
    Vec3 pt[kJoints];
    for (int j = 0; j < kJoints; j++) {
        const int pj = rest.parent[j];
        pt[j] = pj < 0 ? Vec3{} : pt[pj] + rotate(Rm[pj], rest.joint[j] - rest.joint[pj]);
        pm[j] = pt[j] * m;
    }
    const Vec3 eye = (pt[kJointHead] + rotate(Rm[kJointHead], eye_mid - rest.joint[kJointHead])) * m;
    const Quat P = math::quat_yaw(0.4f);
    inputs_from(rig, Rm, pm, eye, P, Vec3{}, k, ts, in);
    // The 60 Hz sample's grips (what inputs_from set) and this frame's.
    body_timing::FramePoses sample, frame;
    sample.time = 1000;
    frame.time = 1000 + 11111111;  // the frame's display time, 11 ms past the grid point
    sample.head = frame.head = in.head;
    for (int s = 0; s < 2; s++) {
        sample.grip[s] = in.grip[s];
        frame.grip[s] = in.grip[s];
        frame.grip[s].pos = in.grip[s].pos + rotate(conj(P), Vec3{0.0f, 0.04f, 0.045f});
        frame.grip[s].rot = math::normalized(in.grip[s].rot * rx(12.0f));
    }
    const float weight[2] = {1.0f, 1.0f};
    body_timing::HandLatch latch;
    latch.update(sample);  // an earlier frame had the sample's poses
    latch.update(frame);
    latch.apply(in, weight);
    auto target = [&](const body_timing::FramePoses &f, int s) {
        return in.eye_target + rotate(P, (grip_wrist_pos(rig, s, f.grip[s].rot, f.grip[s].pos) - f.head.pos) * k);
    };
    float worst_pos = 0, worst_rot = 0, apart = 1e9f;
    for (int pass = 0; pass < 2; pass++) {
        if (pass == 1) {  // the next frame: grips invalid, the latch keeps this frame's
            body_timing::FramePoses lost = frame;
            lost.time += 11111111;
            lost.grip[0].valid = lost.grip[1].valid = false;
            lost.grip[0].pos = lost.grip[1].pos = Vec3{9, 9, 9};
            latch.update(lost);
            latch.apply(in, weight);
        }
        solve_once(rig, in, out);
        fk(rig, out, G, X);
        for (int s = 0; s < 2; s++) {
            const Vec3 want = target(frame, s);
            worst_pos = std::fmax(worst_pos, length(X[bone::kHand[s]] - want));
            apart = std::fmin(apart, length(target(sample, s) - want));
            // The hand's rotation: the located grip's, through P and the wrist's alignment.
            const Quat want_q = math::normalized(P * grip_wrist_rot(rig, s, frame.grip[s].rot) * rig.align[kJointWrist[s]]);
            worst_rot = std::fmax(worst_rot, qdist_deg(G[bone::kHand[s]], want_q));
        }
    }
    CHECK(worst_pos < 1e-4f && worst_rot < 0.05f, "hand timing: hands off the located grips by %.2e m, %.3f deg",
          worst_pos, worst_rot);
    CHECK(apart > 0.04f, "hand timing: the sample's targets are only %.3f m from the frame's", apart);
    CHECK(latch.grip_time(0) == frame.time && latch.grip_time(1) == frame.time, "hand timing: latched grip time");
    std::printf("rig: hand timing: hands on this frame's located grips within %.1e m, %.3f deg (the 60 Hz sample's "
                "targets %.3f m away), kept through an invalid frame\n", worst_pos, worst_rot, apart);
}

static void test_rig(const char *log, const char *dir)
{
    static int16_t parent[kMaxBones];
    static Vec3 t[kMaxBones];
    static Quat q[kMaxBones];
    int bones = 0;
    SmplRest rest;
    Vec3 eye_mid;
    float grip_m[2][9];
    if (!load_skeleton(log, parent, t, q, &bones) || !load_rest(dir, rest, &eye_mid, grip_m)) {
        std::printf("rig: SKIPPED (no skeleton dump in %s or no rest_joints.bin in %s)\n", log, dir);
        return;
    }
    Skeleton sk{bones, parent, t, q};
    static Rig rig;
    const char *why = "";
    CHECK(init(sk, rest, rig, &why), "init: %s", why);
    if (!rig.ok) return;
    // The grip -> wrist mapping the rig carries is the baked one (the server's,
    // through poser_shm::RestSkeleton): R_grip · C, p_grip + R_wrist · O.
    {
        std::mt19937 rng(3);
        std::uniform_real_distribution<float> U(-1.0f, 1.0f);
        float worst_r = 0, worst_p = 0;
        for (int i = 0; i < 200; i++) {
            const Quat g = math::normalized({U(rng), U(rng), U(rng), U(rng)});
            const Vec3 gp = {U(rng), U(rng), U(rng)};
            for (int h = 0; h < 2; h++) {
                const float *m = grip_m[h];
                const Quat wr = grip_wrist_rot(rig, h, g);
                // Columns of R_grip · C.
                const Vec3 gx = rotate(g, {1, 0, 0}), gy = rotate(g, {0, 1, 0}), gz = rotate(g, {0, 0, 1});
                for (int c = 0; c < 3; c++) {
                    const Vec3 want = gx * m[c] + gy * m[3 + c] + gz * m[6 + c];
                    const Vec3 axis = {c == 0 ? 1.0f : 0.0f, c == 1 ? 1.0f : 0.0f, c == 2 ? 1.0f : 0.0f};
                    worst_r = std::fmax(worst_r, length(rotate(wr, axis) - want));
                }
                const Vec3 want_p = gp + rotate(wr, rest.grip_offset[h]);
                worst_p = std::fmax(worst_p, length(grip_wrist_pos(rig, h, g, gp) - want_p));
            }
        }
        CHECK(worst_r < 1e-5f && worst_p < 1e-6f, "grip mapping: rotation %.2e, position %.2e", worst_r, worst_p);
        std::printf("rig: grip -> wrist equals the baked matrices: rotation columns %.1e, position %.1e m\n", worst_r,
                    worst_p);
    }
    std::printf("rig: %d bones; alignment deg:", bones);
    for (int j = 0; j < kJoints; j++) std::printf(" %.0f", rig.align_deg[j]);
    std::printf("\n");

    static Inputs in;
    static Output out;
    static Quat G[kMaxBones];
    static Vec3 P[kMaxBones];
    const int child[kJoints] = {-1, 4, 5, 6, 7, 8, 9, 10, 11, 12, -1, -1, 15, 16, 17, -1, 18, 19, 20, 21, -1, -1};

    // a. T-pose facing STAGE -Z: every joint's global rotation is the half
    //    turn; the placement yaw from the pelvis undoes it.
    const Quat half = math::quat_yaw(3.14159265f);
    for (int j = 0; j < kJoints; j++) in.joint_rot[j] = half;
    in.placement = yaw_onto_z(rotate(half, {0, 0, 1}));
    in.head = {};
    in.grip[0] = in.grip[1] = {};
    in.root_parent_q = {};
    in.root_parent_t = {};
    solve_once(rig, in, out);
    fk(rig, out, G, P);
    // Direction-aligned joints (the rests differ in pose: arms, legs) point
    // along SMPL's T-pose segment; rest-relative joints (the torso, the
    // collars: alignment = the reference rotation) keep the character's
    // reference segment, because EgoPoser is at its rest there.
    float worst = 0, worst_rel = 0;
    for (int j = 0; j < kJoints; j++) {
        if (child[j] < 0) continue;
        const int b = kJointToBone[j], c = kJointToBone[child[j]];
        const Vec3 g = unit(P[c] - P[b]);
        const bool rest_relative = qdist_deg(rig.align[j], rig.ref_model_q[b]) < 1e-3f;
        const Vec3 want = rest_relative ? unit(rig.ref_model_t[c] - rig.ref_model_t[b])
                                        : unit(rest.joint[child[j]] - rest.joint[j]);
        const float e = std::acos(std::fmin(1.0f, math::dot(g, want))) * 57.29578f;
        if (rest_relative) worst_rel = std::fmax(worst_rel, e);
        else worst = std::fmax(worst, e);
        CHECK(e < 0.5f, "T-pose segment %d (%s) off by %.2f deg", j, rest_relative ? "rest-relative" : "aligned", e);
    }
    std::printf("rig: T-pose: aligned segments worst %.3f deg, rest-relative segments at their reference worst %.3f deg\n",
                worst, worst_rel);

    // b. The reference pose back: R_j = D_j⁻¹ (D_j = A_j · Gref⁻¹), P = I.
    for (int j = 0; j < kJoints; j++) {
        const Quat d = rig.align[j] * conj(rig.ref_model_q[kJointToBone[j]]);
        in.joint_rot[j] = conj(d);
    }
    in.placement = {};
    solve_once(rig, in, out);
    worst = 0;
    for (int b = bone::kRoot + 1; b < rig.bones; b++) {
        if (!rig.in_root[b]) continue;
        const float e = qdist_deg(out.local_q[b], rig.ref_q[b]);
        if (e > worst) worst = e;
        CHECK(e < 0.1f, "reference local of bone %d off by %.3f deg", b, e);
    }
    std::printf("rig: reference pose: worst local %.4f deg\n", worst);

    test_consistency(sk, rest, rig);
    test_mismatch(rig, rest, eye_mid);
    test_planting(rig, rest, eye_mid);
    test_hand_timing(rig, rest, eye_mid);
}

int main(int argc, char **argv)
{
    test_helpers();
    test_ik();
    if (argc >= 3) {
        test_rig(argv[1], argv[2]);
    } else {
        std::printf("rig: SKIPPED (pass <carrier log with a skeleton dump> <data/egoposer>)\n");
    }
    std::printf("%s (%d failures)\n", g_fail == 0 ? "PASS" : "FAIL", g_fail);
    return g_fail == 0 ? 0 : 1;
}
