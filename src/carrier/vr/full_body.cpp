// The tracked full body, first slice — see full_body.hpp.

#include "vr/full_body.hpp"

#include <windows.h>

#include <cmath>
#include <cstdio>
#include <cstring>

#include "hooks/frame_tick.hpp"
#include "log.hpp"
#include "vr/body_retarget.hpp"
#include "vr/camera_table.hpp"
#include "vr/first_person.hpp"
#include "vr/poser_link.hpp"
#include "vr/render_size.hpp"
#include "vr/tracking.hpp"

namespace mc2vr::full_body {

namespace {

using math::conj;
using math::Quat;
using math::rotate;
using math::Vec3;
namespace br = body_retarget;
namespace bc = hooks::body_controller;

bool g_preview = false;

// The body may trail the newest tracking sample by this many 60 Hz samples
// (the server infers at 60/s on the newest; a stalled server falls behind).
constexpr int64_t kMaxBodyLag = 30;
// Re-attach when the attached controller got no OnPose for this long while
// the camera follows its character (the runtime was rebuilt under us).
constexpr uint64_t kWatchdogFrames = 120;
constexpr uint64_t kRetryFrames = 90;
// A refused attach is retried (the runtime may not exist yet right after a
// spawn; the skeleton dump saw two refusals there); this many is fatal.
constexpr uint32_t kMaxAttachFails = 7;
// Frames that can't be posed hold the last posed pose; this long without a
// posed frame (or after attaching, without the first) is fatal.
constexpr ULONGLONG kMaxUnposedMs = 2000;

// ---- update thread state ----
uint32_t g_cam_handle = 0;
uint64_t g_cam_frame = 0;
bool g_cam_on_foot = false;
uint64_t g_attach_frame = 0, g_retry_frame = 0;
uint32_t g_attaches = 0, g_attach_fails = 0;

// The rig, per skeleton.
br::Rig g_rig;
const void *g_rig_skeleton = nullptr;  // the skeleton g_rig (or its failure) is for
bool g_rig_failed = false;

// The camera base (the view's rows, last frame): the facing's K.
float g_base_rows[12];

// This frame's posed result, for the camera.
uint64_t g_posed_frame = 0;
Vec3 g_eye_model;

// The last posed locals (the Root's subtree), re-written while a frame can't
// be posed; and when the last frame was posed (or the writer attached).
Vec3 g_last_t[br::kMaxBones];
Quat g_last_q[br::kMaxBones];
bool g_have_last = false;
ULONGLONG g_last_posed_ms = 0;

// ---- 10 s window (update thread writes; the poller reads approximately) ----
// Why a frame wasn't posed. Not on foot / no HMD are states where the
// stock game is right (another camera class; first person without the
// headset); the rest are errors: first person with the HMD requires the body
// (the last pose is held; kMaxUnposedMs of them is fatal).
enum Skip { kNotOnFoot, kNoHmd, kUndecodable, kSkeleton, kNoBody, kStale, kNoHead, kSkipCount };
const char *const kSkipName[kSkipCount] = {"notOnFoot", "noHmd", "undecodable", "skeleton",
                                           "noBody",    "stale", "noHead"};
const char *const kErrorText[kSkipCount] = {
    nullptr,
    nullptr,
    "the pose handed to the controller could not be decoded",
    "the character's skeleton is not the mapped player skeleton",
    "no body from the poser server (link not connected or server not serving: see the poser: lines)",
    "the poser server's body trails the tracking samples by more than 0.5 s (server stalled)",
    "no HMD pose for this frame (camera-table union pose or STAGE-in-LOCAL missing)",
};
struct Window {
    uint64_t posed = 0, camera = 0;
    uint64_t skip[kSkipCount] = {};
    double eye_err_sum = 0;
    float eye_err_max = 0;
    uint64_t ik[2] = {};
    double hand_err_sum[2] = {};
    float hand_err_max[2] = {};
    float last_eye_y = 0, last_hmd_y = 0, last_yaw_deg = 0;
};
Window w;
bool g_error_logged[kSkipCount];  // this window

bool wanted() { return first_person::enabled() || g_preview; }

void skip(Skip why)
{
    w.skip[why]++;
    if (kErrorText[why] == nullptr) return;
    if (GetTickCount64() - g_last_posed_ms > kMaxUnposedMs) {
        fatal("body: no posed frame for %llu ms; first person needs the tracked body: %s",
              (unsigned long long)kMaxUnposedMs, kErrorText[why]);
    }
    if (!g_error_logged[why]) {
        g_error_logged[why] = true;
        MC2VR_LOG("body: ERROR — frame not posed, holding the last pose: %s", kErrorText[why]);
    }
}

// The write contract (skeleton.md): locals with scale 1, the written bones
// (the Root's whole subtree, so their descendants too) model-dirty, model
// space out of sync.
void write_locals(bc::PoseView &v, const Vec3 *t, const Quat *q)
{
    for (int b = br::bone::kRoot; b < g_rig.bones; b++) {
        if (!g_rig.in_root[b]) continue;
        game::QsTransform &l = v.local[b];
        l.t[0] = t[b].x;
        l.t[1] = t[b].y;
        l.t[2] = t[b].z;
        l.q[0] = q[b].x;
        l.q[1] = q[b].y;
        l.q[2] = q[b].z;
        l.q[3] = q[b].w;
        l.s[0] = l.s[1] = l.s[2] = 1.0f;
        v.flags[b] = game::hka_pose::kFlagModelDirty;
    }
    *v.model_in_sync = 0;
}

// An error frame: skip(why), then re-write the last posed pose (and keep the
// camera on its eye) so the stock animation never shows in between.
void hold(bc::PoseView &v, Skip why)
{
    skip(why);
    if (!g_have_last) return;
    write_locals(v, g_last_t, g_last_q);
    // The camera keeps the last posed eye when this frame's HMD pose exists
    // (on_view subtracts its offset).
    Quat hq;
    Vec3 hp;
    if (camera_table::frame_union(&hq, &hp)) g_posed_frame = hooks::frame_count();
}

// Model transform of bone i as the pose holds it before our write.
void model_of(const bc::PoseView &v, int i, Quat *q, Vec3 *t, int depth = 0)
{
    const game::QsTransform &l = v.local[i];
    if ((v.flags[i] & game::hka_pose::kFlagLocalDirty) != 0) {  // model authoritative
        const game::QsTransform &m = v.model[i];
        *q = math::normalized({m.q[0], m.q[1], m.q[2], m.q[3]});
        *t = {m.t[0], m.t[1], m.t[2]};
        return;
    }
    const Quat lq = math::normalized({l.q[0], l.q[1], l.q[2], l.q[3]});
    const Vec3 lt = {l.t[0], l.t[1], l.t[2]};
    const int p = v.parent[i];
    if (p < 0 || p >= i || depth > 64) {
        *q = lq;
        *t = lt;
        return;
    }
    Quat pq;
    Vec3 pt;
    model_of(v, p, &pq, &pt, depth + 1);
    *q = math::normalized(pq * lq);
    *t = pt + rotate(pq, lt);
}

// The rig for this skeleton (built once per skeleton pointer).
bool ensure_rig(const bc::PoseView &v)
{
    if (v.skeleton == g_rig_skeleton) return !g_rig_failed;
    poser_link::RestSkeleton rs;
    if (!poser_link::rest(rs)) return false;  // the link isn't serving: noBody
    static Vec3 ref_t[br::kMaxBones];
    static Quat ref_q[br::kMaxBones];
    const int n = v.bones < br::kMaxBones ? v.bones : br::kMaxBones;
    for (int i = 0; i < n; i++) {
        ref_t[i] = {v.ref[i].t[0], v.ref[i].t[1], v.ref[i].t[2]};
        ref_q[i] = {v.ref[i].q[0], v.ref[i].q[1], v.ref[i].q[2], v.ref[i].q[3]};
    }
    br::Skeleton sk;
    sk.bones = v.bones;
    sk.parent = v.parent;
    sk.ref_t = ref_t;
    sk.ref_q = ref_q;
    br::SmplRest sr;
    for (int j = 0; j < br::kJoints; j++) {
        sr.parent[j] = rs.parent[j];
        sr.joint[j] = {rs.joint[j][0], rs.joint[j][1], rs.joint[j][2]};
    }
    const char *reason = "";
    g_rig_skeleton = v.skeleton;
    g_rig_failed = !br::init(sk, sr, g_rig, &reason);
    if (g_rig_failed) {
        fatal("body: skeleton %p (%d bones) is not the mapped player skeleton: %s", v.skeleton, v.bones, reason);
    }
    const float *d = g_rig.align_deg;
    MC2VR_LOG("body: rig ready for skeleton %p: rest alignment (deg) pelvis %.0f hips %.0f/%.0f knees %.0f/%.0f "
              "ankles %.0f/%.0f spine %.0f/%.0f/%.0f neck %.0f collars %.0f/%.0f shoulders %.0f/%.0f elbows "
              "%.0f/%.0f wrists %.0f/%.0f | arm %.3f+%.3f m",
              v.skeleton, d[0], d[1], d[2], d[4], d[5], d[7], d[8], d[3], d[6], d[9], d[12], d[13], d[14], d[16],
              d[17], d[18], d[19], d[20], d[21], g_rig.upper_len[0], g_rig.lower_len[0]);
    return true;
}

bool tracked(const tracking::Pose &p) { return (p.flags & tracking::kValid) == tracking::kValid; }

} // namespace

bool set_preview(const char *value)
{
    if (strcmp(value, "orbit") == 0) g_preview = true;
    else if (strcmp(value, "off") == 0) g_preview = false;
    else return false;
    MC2VR_LOG("body: body_preview=%s", value);
    return true;
}

bool preview() { return g_preview; }

void on_camera_target(uint32_t handle, bool on_foot)
{
    const uint64_t now = hooks::frame_count();
    g_cam_handle = handle;
    g_cam_frame = now;
    g_cam_on_foot = on_foot;
    if (!wanted() || handle == 0 || !render_size::hmd_in_use()) return;

    const uint32_t attached = bc::attached_handle();
    if (attached == handle) {
        const uint64_t last = bc::last_pose_frame();
        const uint64_t ref = last != 0 ? last : g_attach_frame;
        if (now - ref <= kWatchdogFrames) return;
        MC2VR_LOG("body: no OnPose from the controller on %08X for %llu frames — re-attaching", handle,
                  (unsigned long long)(now - ref));
    } else if (attached != 0) {
        MC2VR_LOG("body: camera target changed %08X -> %08X — detaching", attached, handle);
    }
    if (now < g_retry_frame) return;
    if (!bc::attach(handle)) {
        g_retry_frame = now + kRetryFrames;
        if (++g_attach_fails >= kMaxAttachFails) {
            fatal("body: BoneControllerRuntime_AddController refused character %08X %u times", handle,
                  g_attach_fails);
        }
        MC2VR_LOG("body: BoneControllerRuntime_AddController refused character %08X (failure %u of %u; retry in "
                  "%llu frames)", handle, g_attach_fails, kMaxAttachFails, (unsigned long long)kRetryFrames);
        return;
    }
    g_attach_fails = 0;
    g_have_last = false;  // a new character: nothing to hold yet
    g_last_posed_ms = GetTickCount64();
    g_attach_frame = now;
    g_attaches++;
    MC2VR_LOG("body: pose writer attached to character %08X (priority %d, attach #%u, frame %llu)", handle,
              bc::kPriority, g_attaches, (unsigned long long)now);
}

void on_pose_undecodable(uint32_t) { skip(kUndecodable); }  // nothing to write into

void on_pose(uint32_t handle, bc::PoseView &v)
{
    const uint64_t now = hooks::frame_count();
    if (!wanted() || !render_size::hmd_in_use()) return skip(kNoHmd);
    if (handle != g_cam_handle || now - g_cam_frame > 2 || !g_cam_on_foot) return skip(kNotOnFoot);
    if (!ensure_rig(v)) return hold(v, kNoBody);  // a skeleton mismatch is fatal in ensure_rig

    static poser_link::Body body;  // update thread
    if (!poser_link::latest(body)) return hold(v, kNoBody);
    tracking::Sample s;
    if (tracking::read_latest(&s, 1) != 1) return hold(v, kNoHead);
    if (s.grid - body.grid > kMaxBodyLag) return hold(v, kStale);

    // The HMD as this frame's camera-table fill will render it (LOCAL), in STAGE.
    Quat hq_local;
    Vec3 hp_local;
    tracking::Pose t2l;
    if (!camera_table::frame_union(&hq_local, &hp_local) || !tracking::tracking_in_local(&t2l)) return hold(v, kNoHead);
    const Quat q_ls = math::normalized(t2l.rot);  // STAGE -> LOCAL
    br::Tracked head;
    head.valid = true;
    head.rot = math::normalized(conj(q_ls) * hq_local);
    head.pos = rotate(conj(q_ls), hp_local - t2l.pos);

    game::Pose world{};
    if (!game::PoseStore_GetPoseByHandle(handle, &world)) return skip(kNotOnFoot);
    const Quat wq = math::normalized({world.quat[0], world.quat[1], world.quat[2], world.quat[3]});

    // Facing: W · P = K · Q (full_body.hpp), K = the camera base's LOCAL ->
    // world rotation, last frame's (the camera runs after the animation).
    const float *r = g_base_rows;
    const Vec3 R = {-r[0], -r[1], -r[2]}, U = {r[4], r[5], r[6]}, F = {r[8], r[9], r[10]};
    const Quat K = math::quat_from_basis(R, U, -F);
    const Quat P = br::yaw_of(conj(wq) * K * q_ls);
    // The eyes' target: where the camera puts the HMD (the fill's offset along
    // the camera base, relative to the character origin as the first-person
    // camera has it), in model space.
    const Vec3 eye_target = rotate(conj(wq), camera_table::union_offset(g_base_rows, hp_local));

    static br::Inputs in;
    static br::Output out;
    for (int j = 0; j < br::kJoints; j++) {
        const float *g = body.joint[j].global_rot;
        in.joint_rot[j] = math::normalized({g[0], g[1], g[2], g[3]});
    }
    in.pelvis_pos = {body.joint[0].pos[0], body.joint[0].pos[1], body.joint[0].pos[2]};
    in.placement = P;
    in.head = head;
    // The grips relative to the head, from the last sample where both were
    // valid: a lost grip fades out from there with the server's hand weight
    // (poser_shm::Body::hand_tracked; VR practice: relax, don't freeze or snap).
    static Vec3 last_head_pos;
    static tracking::Pose last_grip[2];
    static bool have_grip[2] = {};
    const bool head_sample = tracked(s.pose[tracking::kHead]);
    if (head_sample) last_head_pos = s.pose[tracking::kHead].pos;
    for (int side = 0; side < 2; side++) {
        const tracking::Pose &g = s.pose[tracking::kGripLeft + side];
        if (head_sample && tracked(g)) {
            last_grip[side] = g;
            have_grip[side] = true;
        }
        in.grip[side].valid = have_grip[side];
        in.grip[side].rot = math::normalized(last_grip[side].rot);
        in.grip[side].pos = last_grip[side].pos;
        in.grip[side].weight = body.hand_tracked[side];
    }
    in.hand_origin = last_head_pos;
    in.eye_target = eye_target;
    model_of(v, v.parent[br::bone::kRoot], &in.root_parent_q, &in.root_parent_t);

    br::solve(g_rig, in, out);

    write_locals(v, out.local_t, out.local_q);
    std::memcpy(g_last_t, out.local_t, sizeof(Vec3) * g_rig.bones);
    std::memcpy(g_last_q, out.local_q, sizeof(Quat) * g_rig.bones);
    g_have_last = true;
    g_last_posed_ms = GetTickCount64();

    g_posed_frame = now;
    g_eye_model = out.eye;

    w.posed++;
    w.eye_err_sum += out.body_offset;
    if (out.body_offset > w.eye_err_max) w.eye_err_max = out.body_offset;
    for (int side = 0; side < 2; side++) {
        if (!out.ik[side]) continue;
        w.ik[side]++;
        w.hand_err_sum[side] += out.hand_error[side];
        if (out.hand_error[side] > w.hand_err_max[side]) w.hand_err_max[side] = out.hand_error[side];
    }
    w.last_eye_y = out.eye.y;
    w.last_hmd_y = head.pos.y;
    const Vec3 f = rotate(P, Vec3{0, 0, 1});
    w.last_yaw_deg = std::atan2(f.x, f.z) * 57.29578f;
}

bool on_view(const game::Pose &character, float *mtx, bool first_person_view)
{
    std::memcpy(g_base_rows, mtx, sizeof(g_base_rows));
    if (!first_person_view || g_posed_frame != hooks::frame_count()) return false;

    // base + the fill's HMD offset = the posed eye (world).
    const Quat wq = math::normalized({character.quat[0], character.quat[1], character.quat[2], character.quat[3]});
    const Vec3 eye_world = Vec3{character.pos[0], character.pos[1], character.pos[2]} + rotate(wq, g_eye_model);
    Quat hq;
    Vec3 hp;
    camera_table::frame_union(&hq, &hp);  // valid: this frame was posed with it
    math::store3(&mtx[12], eye_world - camera_table::union_offset(mtx, hp));
    w.camera++;
    return true;
}

void report_window()
{
    if (!wanted()) return;
    const Window win = w;
    w = Window{};
    std::memset(g_error_logged, 0, sizeof(g_error_logged));
    char skips[256];
    int n = 0;
    for (int i = 0; i < kSkipCount && n < (int)sizeof(skips) - 32; i++) {
        if (win.skip[i] != 0) n += snprintf(skips + n, sizeof(skips) - n, " %s=%llu", kSkipName[i],
                                            (unsigned long long)win.skip[i]);
    }
    if (n == 0) snprintf(skips, sizeof(skips), " none");
    auto avg = [](double sum, uint64_t k) { return k != 0 ? (float)(sum / (double)k) * 100.0f : 0.0f; };
    MC2VR_LOG("body: window attached=%08X (attaches %u, attach failures %u)%s | posed=%llu camera=%llu | skipped:%s | "
              "body offset avg %.1f max %.1f cm | hand-grip err after IK L avg %.1f max %.1f (%llu) R avg %.1f max "
              "%.1f (%llu) cm | last eye y %.2f hmd y %.2f facing %.0f deg",
              bc::attached_handle(), g_attaches, g_attach_fails, g_preview ? " preview=orbit" : "", (unsigned long long)win.posed, (unsigned long long)win.camera, skips,
              avg(win.eye_err_sum, win.posed), win.eye_err_max * 100.0f, avg(win.hand_err_sum[0], win.ik[0]),
              win.hand_err_max[0] * 100.0f, (unsigned long long)win.ik[0], avg(win.hand_err_sum[1], win.ik[1]),
              win.hand_err_max[1] * 100.0f, (unsigned long long)win.ik[1], win.last_eye_y, win.last_hmd_y,
              win.last_yaw_deg);
}

} // namespace mc2vr::full_body
