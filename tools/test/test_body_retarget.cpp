// The full-body retarget's math (vr/body_retarget.cpp, docs/full_body.md):
//   - always: the quaternion helpers and the analytic two-bone IK (reach,
//     bone lengths, bend side, clamping out of reach);
//   - with the real skeletons: the game skeleton from a carrier log with a
//     debug_skeleton_dump ("skel:" lines) and the SMPL-H rest joints from
//     data/egoposer/rest_joints.bin (both stay out of the repository):
//       a T-pose body puts every mapped game segment along SMPL's;
//       a body whose segments hang like the game's reference pose gives back
//         the reference locals;
//       with the head and the grips tracked, independent FK of the written
//         locals puts the eyes at the HMD height and the hands on their targets.
//   wine build/win32/bin/mc2vr_body_retarget_test.exe [<carrier log> <data/egoposer>]
#include <cmath>
#include <cstdio>
#include <cstring>
#include <random>

#include "vr/body_retarget.hpp"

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
    // The grip -> wrist frames are proper rotations equal to the poser's matrices.
    const Vec3 c0 = rotate(grip_to_wrist(0), {1, 0, 0});
    CHECK(length(c0 - Vec3{0, -1, 0}) < 1e-5f, "left C column 0");
    const Vec3 c1 = rotate(grip_to_wrist(1), {0, 1, 0});
    CHECK(length(c1 - Vec3{1, 0, 0}) < 1e-5f, "right C column 1");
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

static bool load_rest(const char *dir, SmplRest &rest)
{
    char path[512];
    std::snprintf(path, sizeof(path), "%s/rest_joints.bin", dir);
    FILE *f = std::fopen(path, "rb");
    if (f == nullptr) return false;
    unsigned char buf[384];
    const bool ok = std::fread(buf, 1, sizeof(buf), f) == sizeof(buf) && std::memcmp(buf, "MC2SMPLJ", 8) == 0;
    std::fclose(f);
    if (!ok) return false;
    std::memcpy(rest.parent, buf + 16, sizeof(rest.parent));
    for (int j = 0; j < kJoints; j++) {
        float v[3];
        std::memcpy(v, buf + 104 + j * 12, 12);
        rest.joint[j] = {v[0], v[1], v[2]};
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

static void test_rig(const char *log, const char *dir)
{
    static int16_t parent[kMaxBones];
    static Vec3 t[kMaxBones];
    static Quat q[kMaxBones];
    int bones = 0;
    SmplRest rest;
    if (!load_skeleton(log, parent, t, q, &bones) || !load_rest(dir, rest)) {
        std::printf("rig: SKIPPED (no skeleton dump in %s or no rest_joints.bin in %s)\n", log, dir);
        return;
    }
    Skeleton sk{bones, parent, t, q};
    static Rig rig;
    const char *why = "";
    CHECK(init(sk, rest, rig, &why), "init: %s", why);
    if (!rig.ok) return;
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
    solve(rig, in, out);
    fk(rig, out, G, P);
    float worst = 0;
    for (int j = 0; j < kJoints; j++) {
        if (child[j] < 0) continue;
        const Vec3 g = unit(P[kJointToBone[child[j]]] - P[kJointToBone[j]]);
        const Vec3 s = unit(rest.joint[child[j]] - rest.joint[j]);
        const float e = std::acos(std::fmin(1.0f, math::dot(g, s))) * 57.29578f;
        if (e > worst) worst = e;
        CHECK(e < 0.5f, "T-pose segment %d off by %.2f deg", j, e);
    }
    std::printf("rig: T-pose: worst segment %.3f deg\n", worst);

    // b. The reference pose back: R_j = D_j⁻¹ (D_j = A_j · Gref⁻¹), P = I.
    for (int j = 0; j < kJoints; j++) {
        const Quat d = rig.align[j] * conj(rig.ref_model_q[kJointToBone[j]]);
        in.joint_rot[j] = conj(d);
    }
    in.placement = {};
    solve(rig, in, out);
    worst = 0;
    for (int b = bone::kRoot + 1; b < rig.bones; b++) {
        if (!rig.in_root[b]) continue;
        const float e = qdist_deg(out.local_q[b], rig.ref_q[b]);
        if (e > worst) worst = e;
        CHECK(e < 0.1f, "reference local of bone %d off by %.3f deg", b, e);
    }
    std::printf("rig: reference pose: worst local %.4f deg\n", worst);

    // c. Head and grips tracked, a yawed placement: eyes at the HMD height,
    //    hands on their targets (relative to the posed eye), hand rotation the
    //    grip's.
    std::mt19937 rng(3);
    std::uniform_real_distribution<float> U(-1.0f, 1.0f);
    float worst_hand = 0, worst_eye = 0, worst_rot = 0;
    int reachable = 0;
    Quat ref_pose[kJoints];
    for (int j = 0; j < kJoints; j++) ref_pose[j] = in.joint_rot[j];
    for (int k = 0; k < 200; k++) {
        // The body of (b), turned in STAGE; P turns it back to face model +Z.
        in.placement = math::quat_yaw(U(rng) * 3.1f);
        for (int j = 0; j < kJoints; j++) in.joint_rot[j] = conj(in.placement) * ref_pose[j];
        in.head.valid = true;
        in.head.pos = {U(rng) * 2.0f, 1.55f + 0.2f * U(rng), U(rng) * 2.0f};
        in.head.rot = math::normalized(math::quat_yaw(U(rng)) * Quat{0.2f * U(rng), 0, 0.1f * U(rng), 1});
        in.pelvis_pos = in.head.pos - Vec3{0, 0.6f, 0};
        in.hand_origin = in.head.pos;
        for (int s = 0; s < 2; s++) {
            in.grip[s].valid = true;
            in.grip[s].rot = math::normalized({U(rng), U(rng), U(rng), U(rng)});
            // In front of the body (model +Z), below the head, on the hand's side
            // (left = model +X): within reach of the shoulder.
            const Vec3 m = {(s == 0 ? 0.2f : -0.2f) + 0.1f * U(rng), -0.4f + 0.1f * U(rng), 0.25f + 0.1f * U(rng)};
            in.grip[s].pos = in.head.pos + rotate(conj(in.placement), m);
        }
        solve(rig, in, out);
        fk(rig, out, G, P);
        const Vec3 eye = (P[bone::kEyeL] + P[bone::kEyeR]) * 0.5f;
        worst_eye = std::fmax(worst_eye, std::fabs(eye.y - in.head.pos.y));
        worst_eye = std::fmax(worst_eye, length(eye - out.eye));
        for (int s = 0; s < 2; s++) {
            const Quat wr = in.grip[s].rot * grip_to_wrist(s);
            const Vec3 wrist = in.grip[s].pos + rotate(wr, grip_to_wrist_offset(s));
            const Vec3 target = out.eye + rotate(in.placement, wrist - in.hand_origin);
            const float e = length(P[bone::kHand[s]] - target);
            const float reach = rig.upper_len[s] + rig.lower_len[s];
            if (length(target - P[bone::kBicep[s]]) < reach - 1e-3f) {
                worst_hand = std::fmax(worst_hand, e);
                reachable++;
            } else {
                // Out of reach: the arm straight toward the target.
                CHECK(std::fabs(length(target - P[bone::kBicep[s]]) - reach - e) < 1e-3f, "unreachable residual");
            }
            const Quat want = math::normalized(in.placement * wr * rig.align[kJointWrist[s]]);
            worst_rot = std::fmax(worst_rot, qdist_deg(G[bone::kHand[s]], want));
            CHECK(std::fabs(e - out.hand_error[s]) < 1e-4f, "reported hand error %.5f vs %.5f", out.hand_error[s], e);
        }
        // The head bone takes the HMD rotation.
        const Quat head_want = math::normalized(in.placement * view_to_head(in.head.rot) * rig.align[kJointHead]);
        CHECK(qdist_deg(G[bone::kHead], head_want) < 0.05f, "head rotation");
    }
    CHECK(worst_eye < 1e-4f, "eye %.6f m", worst_eye);
    CHECK(worst_hand < 1e-3f, "hand %.6f m", worst_hand);
    CHECK(worst_rot < 0.05f, "hand rotation %.3f deg", worst_rot);
    std::printf("rig: tracked: eye err %.2e m, hand err %.2e m (%d of 400 reachable), hand rotation %.3f deg\n",
                worst_eye, worst_hand, reachable, worst_rot);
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
