// The tracked full body, first slice — see full_body.hpp.

#include "vr/full_body.hpp"
#include "vr/room_scale.hpp"

#include <windows.h>

#include <climits>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "game/vehicle.hpp"
#include "hooks/frame_tick.hpp"
#include "log.hpp"
#include "vr/body_align.hpp"
#include "vr/body_retarget.hpp"
#include "vr/body_timing.hpp"
#include "vr/camera_table.hpp"
#include "vr/poser_link.hpp"
#include "vr/player_calibration.hpp"
#include "vr/render_size.hpp"
#include "vr/seat_view.hpp"
#include "vr/steering_wheel.hpp"
#include "vr/tracking.hpp"
#include "vr/view_rewrite.hpp"
#include "vr/weapons.hpp"

namespace mc2vr::full_body {

namespace {

using math::conj;
using math::Quat;
using math::rotate;
using math::Vec3;
namespace br = body_retarget;
namespace bc = hooks::body_controller;

bool g_preview = false;

// The newest body may trail the frame's display time by this much (the
// server infers at 60/s on the newest sample; a stalled server falls behind).
constexpr int64_t kMaxBodyLagNs = 500ll * 1000 * 1000;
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
bool g_seated = false;  // the last posed frame was seated (br::Inputs::Seated)
uint32_t g_attaches = 0, g_attach_fails = 0;

// The rig, per skeleton.
br::Rig g_rig;
const void *g_rig_skeleton = nullptr;  // the skeleton g_rig (or its failure) is for
bool g_rig_failed = false;
// The solve's bones, per skeleton (also for the rider pose, which needs no
// rig): resolved by name hash (br::resolve_bones).
br::Bones g_bones;
const void *g_bones_skeleton = nullptr;
bool g_bones_ok = false;

// The camera base (the view's rows, last frame): the facing's K.
float g_base_rows[12];

// This frame's posed result, for the camera.
uint64_t g_posed_frame = 0;
StageFrame g_stage;  // the last posed frame's tracked inputs (stage_frame)
Vec3 g_eye_model;

// The served bodies, evaluated at each frame's display time, and the grips
// latched from each frame's located poses (body_timing.hpp).
body_timing::BodyHistory g_history;
body_timing::PlaybackDelay g_delay;  // the body played back behind the display time (a jitter buffer)
body_timing::HandLatch g_hands;
body_timing::BodySample g_prev_body;  // the previous served body (the filter diagnostics)
float g_prev_raw_pelvis[4];

// The feet's stepping state (body_retarget::Plant), per attached character;
// reset after this long without a solve (the feet re-plant at their spots).
br::Plant g_plant;
LARGE_INTEGER g_last_solve{};
constexpr double kPlantResetS = 0.5;

// The two-handed grip (vr/weapons; body_retarget::TwoHand), blended in and
// out over kTwoHandBlendS so the gun and the hands don't snap. A grip on
// another gun or by the other hand waits until the last one blended out.
constexpr float kTwoHandBlendS = 0.12f;
// The lean line's head-pitch bins (degrees below the horizon; Window::lean).
constexpr float kLeanBins[2] = {20.0f, 45.0f};
struct TwoHandBlend {
    float weight = 0.0f;
    int main = 1;
    uint32_t gun = 0;
    Vec3 grab;
};
TwoHandBlend g_two;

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
enum Skip { kNotOnFoot, kNoHmd, kUndecodable, kSkeleton, kNoBody, kStale, kNoHead, kNoHands, kSkipCount };
const char *const kSkipName[kSkipCount] = {"notOnFoot", "noHmd", "undecodable", "skeleton",
                                           "noBody",    "stale", "noHead",      "noHands"};
const char *const kErrorText[kSkipCount] = {
    nullptr,
    nullptr,
    "the pose handed to the controller could not be decoded",
    "the body solve's bones don't resolve on the character's skeleton",
    "no body from the poser server (link not connected or server not serving: see the poser: lines)",
    "the poser server's newest body trails the frame's display time by more than 0.5 s (server stalled)",
    "no HMD pose for this frame (camera-table union pose or STAGE-in-LOCAL missing)",
    "no controller poses located for this frame's display time (tracking: lines)",
};
struct Window {
    uint64_t posed = 0, camera = 0;
    uint64_t skip[kSkipCount] = {};
    float eye_err_max = 0;
    double pelvis_sum = 0;
    float pelvis_max = 0;
    float spine_bend_max = 0;  // the largest single joint's change, deg
    double foot_err_sum[2] = {};
    float foot_err_max[2] = {};
    uint64_t foot_unreachable[2] = {};
    uint64_t ik[2] = {};
    double hand_err_sum[2] = {};
    float hand_err_max[2] = {};
    // Stepping: frames per mode, steps begun by reason (distance, turn,
    // reach), a planted foot's slide in the world (0 by construction while it
    // is reachable), the pelvis's speed, EgoPoser's knee hint.
    uint64_t planted[2] = {}, stepping[2] = {}, steps[2][4] = {};
    double slide_sum[2] = {};
    float slide_max[2] = {};
    double speed_sum = 0;
    float speed_max = 0;
    double knee_hint_sum[2] = {};
    float knee_hint_max[2] = {};
    // Swivels: the elbows' (EgoPoser's own, posed; + outward) sums and frames
    // inward of -15° each over the IK frames, frames whose pole came from
    // EgoPoser's swivel; EgoPoser's own knee swivel over its bent-leg frames.
    double swivel_sum[2][2] = {};
    uint64_t swivel_n[2] = {}, swivel_inward[2][2] = {}, swivel_from_ego[2] = {};
    double knee_swivel_sum[2] = {};
    uint64_t knee_swivel_n[2] = {};
    // Reach: planted feet off their target (> 1 cm after the leg IK), the leg
    // gap under the hip, the posture's offset capped by the straight spine.
    uint64_t planted_off[2] = {};
    double gap_sum[2] = {};
    float gap_max[2] = {-1e9f, -1e9f};
    uint64_t posture_capped = 0;
    // The hip height from EgoPoser's posture (standing frames): its posture
    // raw and applied, the Root below its straight-legged height (the
    // posture's, as posed), the spine's share
    // (+ compressed) and the knees' (a raise the spine left), the knee flexion.
    uint64_t posture_n = 0, posture_bent = 0, spine_saturated = 0;
    double posture_raw_sum = 0, posture_sum = 0, stand_ref_sum = 0;
    float posture_raw_min = 1e9f, posture_raw_max = -1e9f;
    double below_sum[2] = {};
    float below_max[2] = {-1e9f, -1e9f};
    double spine_took_sum = 0, knees_took_sum = 0;
    float spine_took_max = -1e9f, spine_took_min = 1e9f, knees_took_max = 0;
    double knee_flex_sum[2] = {};
    float knee_flex_max[2] = {};
    // The pelvis behind the head by the head's pitch (standing frames; bins
    // kLeanBins, degrees down): horizontal distances along the head's
    // heading, player metres; EgoPoser's pelvis behind its head joint and
    // behind the HMD, the posed Root behind the posed eyes (/ k), the HMD's
    // height. Offline references: body_placement.md "Pelvis behind the head".
    struct Lean {
        uint64_t n = 0;
        double ego_joint = 0, ego_eye = 0, posed_eye = 0, hmd_y = 0;
    } lean[3];
    // Arms: split by the reach's direction (shoulder -> target in the body
    // frame: forward when its z > 0.8, sideways when |x| > 0.8): per
    // direction and side, the straightest frame, its elbow bend, shoulder
    // offset from the eyes, collar displacement and the spine's largest bend.
    struct ArmPose {
        float straight = 0, flex = 0, spine = 0, collar = 0;
        Vec3 shoulder;
        uint64_t frames = 0;
    } arm_pose[2][2];  // [forward, sideways][side]
    // The gait cycle: frames on, its frequency and duty, frames with both
    // feet in the air, landings kept from crossing; the stance travel per
    // step in exact contact and planned, the slip (and standing foot-frames
    // slipping); over its frames the hip below straight legs, the spine's
    // largest bend, unreachable feet.
    uint64_t gait_frames = 0, flight_frames = 0, crossing_fixed = 0;
    double cycle_hz_sum = 0, duty_sum = 0;
    float cycle_hz_max = 0;
    double carry_sum = 0, demand_sum = 0, slip_sum = 0;
    float slip_max = 0;
    uint64_t stance_n = 0, stance_slip = 0;
    double gait_below_sum = 0, gait_bend_sum = 0;
    float gait_below_max = -1e9f, gait_bend_max = 0;
    uint64_t gait_unreachable[2] = {};
    // The gait's shape: the stride planned and the human gait's for the
    // speed; at touchdowns the ankle's lead ahead of the hips and the toes'
    // lift, at lift-offs the trail behind them and the heel's lift; the
    // standing foot-frames beyond the leg's reach and their contact error.
    double stride_sum = 0, stride_human_sum = 0;
    uint64_t touchdowns = 0, liftoffs = 0, stance_out = 0;
    double td_lead_sum = 0, td_toes_sum = 0, lo_trail_sum = 0, lo_heel_sum = 0, contact_err_sum = 0;
    float td_lead_max = -1e9f, lo_trail_max = -1e9f, lo_heel_max = -1e9f, contact_err_max = 0;
    // The swing: per finished gait swing its peak knee flexion and heel
    // height, over the gait's frames the human swing's for the speed; the
    // travel angle from the facing and the legs' turn at the hips (|deg|),
    // each hip's rotation (+ external) and abduction (+ out), the spine twist
    // the solve added (|deg|); at touchdowns the ankle across the legs from
    // its hip (+ outward) and the abduction's reach, the foot progression
    // angle from the travel direction (|deg|); the contact error by travel direction (|angle|
    // from the facing: < 22.5, 22.5-67.5, 67.5-112.5, 112.5-157.5, beyond).
    uint64_t swings = 0;
    double swing_knee_sum = 0, swing_heel_sum = 0, knee_human_sum = 0, heel_human_sum = 0;
    float swing_knee_max = 0, swing_heel_max = 0;
    double travel_sum = 0, turn_sum = 0, twist_sum = 0, hip_rot_sum[2] = {}, abduct_sum[2] = {}, prog_sum = 0;
    float turn_max = 0, twist_max = 0, hip_rot_max[2] = {}, abduct_max[2] = {}, prog_max = 0;
    double td_lat_sum = 0, lat_limit_sum = 0;
    float td_lat_max = -1e9f;
    uint64_t dir_frames[5] = {}, dir_out[5] = {};
    double dir_err_sum[5] = {};
    // Timing: the hand targets' age (the display time minus the time of the
    // poses the latched grips came from; 0 while tracked), the body's target
    // time past the newest body, the frames carried past it.
    double hand_age_sum = 0;
    uint64_t hand_age_n = 0;
    int64_t hand_age_max = 0;
    double offset_sum = 0;
    int64_t offset_max = INT64_MIN, offset_min = INT64_MAX;
    uint64_t extrapolated = 0;
    int64_t extrapolated_max = 0, overrun_max = 0;  // carried; asked past the cap
    uint64_t body_gaps = 0;
    double delay_sum = 0;      // the jitter buffer's playback delay, ns
    int64_t delay_max = 0;
    // The temporal filter's effect on the served bodies: the pelvis rotation's
    // change between consecutive bodies of a run, per 60 Hz step, deg.
    uint64_t pelvis_n = 0;
    double pelvis_raw_sum = 0, pelvis_filtered_sum = 0;
    // The two-handed grip: frames applied (of them blending), the main hand's
    // aim correction (deg), the support pin's distance from its tracked palm
    // and the support hand's IK error (m).
    uint64_t two_hand = 0, two_hand_blend = 0;
    double correction_sum = 0, pull_sum = 0;
    float correction_max = 0, pull_max = 0, support_err_max = 0;
    float last_eye_y = 0, last_hmd_y = 0, last_yaw_deg = 0, last_scale = 0, last_ground = 0;
};
Window w;
// A gait swing in progress per side: its peak knee flexion and heel height
// so far (outlives the window: a swing may straddle one).
struct SwingTrack {
    bool on[2] = {};
    float knee[2] = {}, heel[2] = {};
} g_swing;
bool g_error_logged[kSkipCount];  // this window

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
    for (int b = g_rig.bone.root; b < g_rig.bones; b++) {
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
// The pelvis as the animation places it. The Root's translation is locked
// (skeleton.md), so an animation moves the hips through Bone_Hips' (and
// Bone_Spine1's) translation: the effective Root is where the Root would be
// with Bone_Hips on its reference offset. The same displacement rule as the
// solve's locals (body_retarget step 5), which writes it back into Bone_Hips.
Vec3 effective_pelvis(const bc::PoseView &v, const br::Bones &bn, Quat root_q, Vec3 hips)
{
    const game::QsTransform &h = v.ref[bn.hips];
    return hips - rotate(root_q, Vec3{h.t[0], h.t[1], h.t[2]});
}

// Every bone's model transform as the animation left it (model_of for all,
// parents first).
void anim_model_all(const bc::PoseView &v, Quat *q, Vec3 *t)
{
    const int n = v.bones < br::kMaxBones ? v.bones : br::kMaxBones;
    for (int i = 0; i < n; i++) {
        if ((v.flags[i] & game::hka_pose::kFlagLocalDirty) != 0) {  // model authoritative
            const game::QsTransform &m = v.model[i];
            q[i] = math::normalized({m.q[0], m.q[1], m.q[2], m.q[3]});
            t[i] = {m.t[0], m.t[1], m.t[2]};
            continue;
        }
        const game::QsTransform &l = v.local[i];
        const Quat lq = math::normalized({l.q[0], l.q[1], l.q[2], l.q[3]});
        const Vec3 lt = {l.t[0], l.t[1], l.t[2]};
        const int p = v.parent[i];
        if (p < 0 || p >= i) {
            q[i] = lq;
            t[i] = lt;
        } else {
            q[i] = math::normalized(q[p] * lq);
            t[i] = t[p] + rotate(q[p], lt);
        }
    }
}

// A bone's model transform in the skeleton's reference pose (FK of its locals).
void ref_model_of(const bc::PoseView &v, int i, Quat *q, Vec3 *t, int depth = 0)
{
    const game::QsTransform &l = v.ref[i];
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
    ref_model_of(v, p, &pq, &pt, depth + 1);
    *q = math::normalized(pq * lq);
    *t = pt + rotate(pq, lt);
}

// The skeleton as body_retarget takes it: the reference pose and the bone
// name hashes (from the hkaBone names). Static storage: one at a time.
br::Skeleton skeleton_of(const bc::PoseView &v)
{
    static Vec3 ref_t[br::kMaxBones];
    static Quat ref_q[br::kMaxBones];
    static uint32_t hash[br::kMaxBones];
    const int n = v.bones < br::kMaxBones ? v.bones : br::kMaxBones;
    for (int i = 0; i < n; i++) {
        ref_t[i] = {v.ref[i].t[0], v.ref[i].t[1], v.ref[i].t[2]};
        ref_q[i] = {v.ref[i].q[0], v.ref[i].q[1], v.ref[i].q[2], v.ref[i].q[3]};
        const uint8_t *b = v.bone[i];
        const char *name = b != nullptr ? *reinterpret_cast<const char *const *>(b + game::hka_bone::kName) : nullptr;
        hash[i] = game::hka_bone_name_hash(name);
    }
    br::Skeleton sk;
    sk.bones = n;  // more than kMaxBones: init() refuses it (v.bones), resolve_bones sees the first kMaxBones
    sk.parent = v.parent;
    sk.name_hash = hash;
    sk.ref_t = ref_t;
    sk.ref_q = ref_q;
    return sk;
}

// The solve's bones for this skeleton, resolved and logged once per skeleton.
bool ensure_bones(const bc::PoseView &v)
{
    if (v.skeleton == g_bones_skeleton) return g_bones_ok;
    g_bones_skeleton = v.skeleton;
    const char *reason = "";
    const br::Skeleton sk = skeleton_of(v);
    g_bones_ok = v.bones <= br::kMaxBones && br::resolve_bones(sk, g_bones, &reason);
    if (!g_bones_ok) {
        MC2VR_LOG("body: ERROR — skeleton %p (%d bones): the body solve's bones don't resolve: %s", v.skeleton,
                  v.bones, v.bones > br::kMaxBones ? "more bones than kMaxBones" : reason);
        return false;
    }
    const br::Bones &b = g_bones;
    MC2VR_LOG("body: skeleton %p (%d bones) bones: root %d hips %d spine %d/%d/%d neck %d head %d eyes %d/%d | "
              "L leg %d/%d/%d/%d arm %d/%d/%d/%d middle %d palm %d | R leg %d/%d/%d/%d arm %d/%d/%d/%d middle %d "
              "palm %d | hierarchy fallback 0x%x",
              v.skeleton, v.bones, b.root, b.hips, b.spine1, b.spine2, b.chest, b.neck, b.head, b.eye[0], b.eye[1],
              b.thigh[0], b.shin[0], b.foot[0], b.toe[0], b.shoulder[0], b.bicep[0], b.forearm[0], b.hand[0],
              b.middle1[0], b.palm[0], b.thigh[1], b.shin[1], b.foot[1], b.toe[1], b.shoulder[1], b.bicep[1],
              b.forearm[1], b.hand[1], b.middle1[1], b.palm[1], (unsigned)b.fallback);
    return true;
}

bool ensure_rig(const bc::PoseView &v)
{
    if (v.skeleton == g_rig_skeleton) return !g_rig_failed;
    poser_link::RestSkeleton rs;
    if (!poser_link::rest(rs)) return false;  // the link isn't serving: noBody
    ensure_bones(v);  // its log line first; init() resolves the same bones
    br::Skeleton sk = skeleton_of(v);
    sk.bones = v.bones;
    br::SmplRest sr;
    sr.eye_height = rs.eye_height;
    sr.head_height = rs.head_height;
    for (int j = 0; j < br::kJoints; j++) {
        sr.parent[j] = rs.parent[j];
        sr.joint[j] = {rs.joint[j][0], rs.joint[j][1], rs.joint[j][2]};
    }
    for (int h = 0; h < 2; h++) {
        const float *q = rs.grip_to_wrist[h];
        sr.grip_rot[h] = {q[0], q[1], q[2], q[3]};
        sr.grip_offset[h] = math::load3(rs.grip_offset[h]);
    }
    const char *reason = "";
    g_rig_skeleton = v.skeleton;
    g_rig_failed = !br::init(sk, sr, g_rig, &reason);
    if (g_rig_failed) {
        fatal("body: skeleton %p (%d bones) can't be posed: %s", v.skeleton, v.bones, reason);
    }
    // The playspace scaled to the character: the player's standing eye height
    // maps onto the character's rest eye height (docs/body_placement.md).
    const float char_eye = 0.5f * (g_rig.ref_model_t[g_rig.bone.eye[0]].y + g_rig.ref_model_t[g_rig.bone.eye[1]].y);
    view_rewrite::set_playspace_scale(char_eye / player_calibration::eye_height());
    const float *d = g_rig.align_deg;
    MC2VR_LOG("body: rig ready for skeleton %p: rest alignment (deg) pelvis %.0f hips %.0f/%.0f knees %.0f/%.0f "
              "ankles %.0f/%.0f spine %.0f/%.0f/%.0f neck %.0f collars %.0f/%.0f shoulders %.0f/%.0f elbows "
              "%.0f/%.0f wrists %.0f/%.0f | arm %.3f+%.3f m, leg %.3f+%.3f m, rest ankle %.3f m",
              v.skeleton, d[0], d[1], d[2], d[4], d[5], d[7], d[8], d[3], d[6], d[9], d[12], d[13], d[14], d[16],
              d[17], d[18], d[19], d[20], d[21], g_rig.upper_len[0], g_rig.lower_len[0], g_rig.thigh_len[0],
              g_rig.shin_len[0], g_rig.ankle_h[0]);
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

bool stage_frame(StageFrame *out)
{
    const uint64_t now = hooks::frame_count();
    if (g_stage.frame == 0 || now - g_stage.frame > 1) return false;
    *out = g_stage;
    return true;
}

uint32_t seated_character()
{
    if (!g_seated || g_cam_handle == 0 || !render_size::hmd_in_use()) return 0;
    if (hooks::frame_count() - g_posed_frame > 1) return 0;
    if (bc::attached_handle() != g_cam_handle) return 0;
    return g_cam_handle;
}

uint32_t tracked_character()
{
    if (!g_cam_on_foot || g_cam_handle == 0 || !render_size::hmd_in_use()) return 0;
    if (hooks::frame_count() - g_cam_frame > 1) return 0;
    if (bc::attached_handle() != g_cam_handle) return 0;
    return g_cam_handle;
}

const float *base_rows() { return tracked_character() != 0 ? g_base_rows : nullptr; }

void on_camera_target(uint32_t handle, bool on_foot)
{
    const uint64_t now = hooks::frame_count();
    g_cam_handle = handle;
    g_cam_frame = now;
    g_cam_on_foot = on_foot;
    if (handle == 0 || !render_size::hmd_in_use()) return;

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
    g_plant.reset();
    g_two = TwoHandBlend{};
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
    bool seated = false;
    // A rider (entering, getting out, an enclosed seat) is never posed: the
    // seat and its animations are the game's (docs/full_body.md); seated in a
    // first-person seat only its upper body is ours. Its animated pelvis and
    // the reference pose's upright pelvis -> eyes give the seat view its eye
    // (vr/seat_view.hpp).
    if (handle == g_cam_handle && game::Rider_GetSeat(handle) != 0) {
        if (ensure_bones(v)) {
            const br::Bones &bn = g_bones;
            Quat q, root_q, hips_q;
            Vec3 pelvis, hips, l, r, ref_pelvis, ref_l, ref_r;
            model_of(v, bn.root, &root_q, &pelvis);
            model_of(v, bn.hips, &hips_q, &hips);
            pelvis = effective_pelvis(v, bn, root_q, hips);
            model_of(v, bn.eye[0], &q, &l);
            model_of(v, bn.eye[1], &q, &r);
            ref_model_of(v, bn.root, &q, &ref_pelvis);
            ref_model_of(v, bn.eye[0], &q, &ref_l);
            ref_model_of(v, bn.eye[1], &q, &ref_r);
            seat_view::RiderPose rp;
            rp.pelvis = pelvis;
            rp.eyes = (l + r) * 0.5f;
            rp.upright = (ref_l + ref_r) * 0.5f - ref_pelvis;
            for (int s = 0; s < 2; s++) model_of(v, bn.palm[s], &q, &rp.palm[s]);
            model_of(v, bn.chest, &q, &rp.chest);
            seat_view::on_rider_pose(handle, rp);
        }
        // Seated in a first-person seat: the upper body follows the trackers
        // from the seat animation's pelvis (br::Inputs::Seated).
        seated = seat_view::pose_seated(handle);
        if (!seated) return skip(kNotOnFoot);
    }
    if (!render_size::hmd_in_use()) return skip(kNoHmd);
    if (!seated && (handle != g_cam_handle || now - g_cam_frame > 2 || !g_cam_on_foot)) return skip(kNotOnFoot);
    if (seated != g_seated) {
        // Standing <-> seated: the held pose belongs to the other posture.
        g_seated = seated;
        g_have_last = false;
        g_plant.reset();
        MC2VR_LOG("body: %s", seated ? "seated: the upper body from the seat animation's pelvis" : "standing");
    }
    if (!ensure_rig(v)) return hold(v, kNoBody);  // a skeleton mismatch is fatal in ensure_rig

    static poser_link::Body body;  // update thread
    if (!poser_link::latest(body)) return hold(v, kNoBody);

    // The HMD as this frame's camera-table fill will render it (LOCAL), in
    // STAGE, and the frame's display time: the time everything below is posed for.
    Quat hq_local;
    Vec3 hp_local;
    int64_t display_time = 0;
    tracking::Pose t2l;
    if (!camera_table::frame_union(&hq_local, &hp_local, &display_time) || !tracking::tracking_in_local(&t2l)) {
        return hold(v, kNoHead);
    }
    if (display_time - body.time > kMaxBodyLagNs) return hold(v, kStale);
    // The controllers located for that same display time (the head's frame).
    tracking::Located located;
    if (!tracking::located_at(display_time, &located)) return hold(v, kNoHands);
    const Quat q_ls = math::normalized(t2l.rot);  // STAGE -> LOCAL
    br::Tracked head;
    head.valid = true;
    head.rot = math::normalized(conj(q_ls) * hq_local);
    head.pos = rotate(conj(q_ls), hp_local - t2l.pos);

    // The served bodies: a new one joins the history (a discontinuity restarts it).
    const body_timing::BodySample served = body_timing::from_shm(body);
    const bool new_body = g_history.empty() || served.seq != g_history.newest().seq;
    if (new_body) {
        const bool restarted = g_history.push(served);
        if (restarted) {
            w.body_gaps++;
        } else {
            const auto angle = [](const float *a, const float *b) {
                const float d = std::fabs(a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3]);
                return 2.0f * std::acos(d < 1.0f ? d : 1.0f) * 57.29578f;
            };
            const float steps = (float)(served.grid - g_prev_body.grid);
            const Quat pf = g_prev_body.rot[0], cf = served.rot[0];
            const float prev_f[4] = {pf.x, pf.y, pf.z, pf.w}, cur_f[4] = {cf.x, cf.y, cf.z, cf.w};
            w.pelvis_n++;
            w.pelvis_raw_sum += angle(g_prev_raw_pelvis, body.raw_pelvis_rot) / steps;
            w.pelvis_filtered_sum += angle(prev_f, cur_f) / steps;
        }
        g_prev_body = served;
        std::memcpy(g_prev_raw_pelvis, body.raw_pelvis_rot, sizeof g_prev_raw_pelvis);
    }
    // Played back behind the display time by the jitter buffer's delay, so
    // the frame interpolates between real bodies instead of extrapolating
    // EgoPoser's noise (body_timing::PlaybackDelay).
    const int64_t delay = g_delay.update(display_time, display_time - g_history.newest().time);
    static body_timing::Resampled at;
    g_history.evaluate(display_time - delay, at);
    w.delay_sum += (double)delay;
    if (delay > w.delay_max) w.delay_max = delay;

    game::Pose world{};
    if (!game::PoseStore_GetPoseByHandle(handle, &world)) return skip(kNotOnFoot);
    const Quat wq = math::normalized({world.quat[0], world.quat[1], world.quat[2], world.quat[3]});

    // Facing: W · P = K · Q (full_body.hpp), K = the camera base's LOCAL ->
    // world rotation, last frame's (the camera runs after the animation).
    // Seated: the seat view's mapping (vr/seat_view.hpp), exact this frame.
    Quat P;
    Quat K{};  // the alignment check's
    Vec3 seated_eye;
    if (seated) {
        if (!seat_view::seated_frame(hp_local, &seated_eye, &P)) return hold(v, kNoHead);
    } else {
        const float *r = g_base_rows;
        const Vec3 R = {-r[0], -r[1], -r[2]}, U = {r[4], r[5], r[6]}, F = {r[8], r[9], r[10]};
        K = math::quat_from_basis(R, U, -F);
        P = br::yaw_of(conj(wq) * K * q_ls);
    }
    // The eyes' target: where the camera puts the HMD (the fill's offset along
    // the camera base, relative to the character origin as the first-person
    // camera has it), in model space.
    // Proportional height: the playspace is scaled to the character (set at
    // rig set-up, view_rewrite::playspace_scale). The fill's offset already
    // carries it; the STAGE heights and the offsets from the head take it here.
    const float scale = view_rewrite::playspace_scale();
    Vec3 eye_target = rotate(conj(wq), camera_table::union_offset(g_base_rows, camera_table::anchored(hp_local)));
    // The ground: the skeleton's origin bone as the animation grounded it.
    Quat ground_q;
    Vec3 ground_t;
    model_of(v, 0, &ground_q, &ground_t);
    eye_target.y = ground_t.y + head.pos.y * scale;  // the HMD's height above the STAGE floor, from the ground
    if (seated) eye_target = seated_eye;  // where the seat view renders the eyes

    static br::Inputs in;
    static br::Output out;
    for (int j = 0; j < br::kJoints; j++) {
        in.joint_rot[j] = at.rot[j];
        in.joint_pos[j] = at.pos[j];
    }
    in.placement = P;
    in.head = head;
    // The grips relative to the head, from this frame's located poses; a
    // frame without a valid grip keeps the last valid one, which fades out
    // with the server's hand weight (poser_shm::Body::hand_tracked; VR
    // practice: relax, don't freeze or snap).
    body_timing::FramePoses fp;
    fp.time = located.time;
    const auto tracked_pose = [](const tracking::Pose &p) {
        br::Tracked t;
        t.valid = tracked(p);
        t.rot = math::normalized(p.rot);
        t.pos = p.pos;
        return t;
    };
    fp.head = tracked_pose(located.pose[tracking::kHead]);
    fp.grip[0] = tracked_pose(located.pose[tracking::kGripLeft]);
    fp.grip[1] = tracked_pose(located.pose[tracking::kGripRight]);
    g_hands.update(fp);
    g_hands.apply(in, body.hand_tracked);
    in.eye_target = eye_target;
    in.scale = scale;
    in.ground_y = ground_t.y;
    w.last_ground = ground_t.y;
    w.last_scale = scale;
    model_of(v, v.parent[g_rig.bone.root], &in.root_parent_q, &in.root_parent_t);
    in.world_q = wq;
    in.world_t = {world.pos[0], world.pos[1], world.pos[2]};
    // Seated: the seat animation's pelvis and legs (model space).
    static Quat anim_q[br::kMaxBones];
    static Vec3 anim_t[br::kMaxBones];
    in.seated.on = seated;
    for (int s = 0; s < 2; s++) {
        Vec3 palm;
        const bool pinned = seated && steering_wheel::hand_pin(s, &palm);
        in.hand_pin[s].weight = pinned ? 1.0f : 0.0f;
        if (pinned) in.hand_pin[s].palm = palm;
    }
    if (seated) {
        anim_model_all(v, anim_q, anim_t);
        in.seated.anim_q = anim_q;
        in.seated.root_t = effective_pelvis(v, g_rig.bone, anim_q[g_rig.bone.root], anim_t[g_rig.bone.hips]);
        g_plant.reset();  // no stepping: the feet restart when standing
    }
    LARGE_INTEGER now_qpc, freq;
    QueryPerformanceCounter(&now_qpc);
    QueryPerformanceFrequency(&freq);
    const double since = g_last_solve.QuadPart != 0
                             ? (double)(now_qpc.QuadPart - g_last_solve.QuadPart) / (double)freq.QuadPart
                             : kPlantResetS + 1.0;
    g_last_solve = now_qpc;
    if (since > kPlantResetS) g_plant.reset();
    in.dt = since > kPlantResetS ? 0.0f : (float)since;

    // The two-handed grip, while both controllers are tracked this frame.
    weapons::TwoHandGrip grip2;
    float two_target = 0.0f;
    if (weapons::two_hand_grip(&grip2) && fp.grip[0].valid && fp.grip[1].valid &&
        (g_two.weight == 0.0f || (grip2.main == g_two.main && grip2.gun == g_two.gun))) {
        g_two.main = grip2.main;
        g_two.gun = grip2.gun;
        g_two.grab = math::load3(grip2.grab);
        two_target = 1.0f;
    }
    if (in.dt <= 0.0f) {
        g_two.weight = two_target;  // after a pause: no blend
    } else {
        const float step = in.dt / kTwoHandBlendS;
        g_two.weight = two_target > g_two.weight ? std::fmin(two_target, g_two.weight + step)
                                                 : std::fmax(two_target, g_two.weight - step);
    }
    in.two_hand.weight = g_two.weight;
    in.two_hand.main = g_two.main;
    in.two_hand.grab = g_two.grab;

    br::solve(g_rig, in, g_plant, out);

    write_locals(v, out.local_t, out.local_q);
    std::memcpy(g_last_t, out.local_t, sizeof(Vec3) * g_rig.bones);
    std::memcpy(g_last_q, out.local_q, sizeof(Quat) * g_rig.bones);
    g_have_last = true;
    g_last_posed_ms = GetTickCount64();

    g_posed_frame = now;
    // The camera is the HMD exactly: its target (the posed eyes sit on it,
    // out.eye_error).
    g_eye_model = eye_target;

    // The alignment check (vr/body_align.hpp): standing, against the located head.
    if (!seated && fp.head.valid) {
        body_align::Solved al;
        al.frame = now;
        al.wq = wq;
        al.wt = in.world_t;
        al.P = P;
        al.q_ls = q_ls;
        al.K = K;
        al.k = scale;
        al.eye_model = eye_target;
        al.head_union_pos = head.pos;
        al.head_union_rot = head.rot;
        al.head_loc_pos = fp.head.pos;
        al.head_loc_rot = fp.head.rot;
        for (int s = 0; s < 2; s++) {
            al.hand_ok[s] = out.ik[s] && fp.grip[s].valid && in.grip[s].weight >= 0.999f && !out.two_hand &&
                            in.hand_pin[s].weight <= 0.0f;
            al.hand_model[s] = out.hand[s];
            const Vec3 wrist = br::grip_wrist_pos(g_rig, s, in.grip[s].rot, in.grip[s].pos);
            al.hand_expect[s] = rotate(conj(fp.head.rot), wrist - fp.head.pos) * scale;
        }
        body_align::on_solved(al);
    }

    w.posed++;
    for (int side = 0; side < 2; side++) {
        if (g_hands.grip_time(side) == 0) continue;
        const int64_t age = display_time - g_hands.grip_time(side);
        w.hand_age_sum += (double)age;
        w.hand_age_n++;
        w.hand_age_max = age > w.hand_age_max ? age : w.hand_age_max;
    }
    w.offset_sum += (double)at.offset_ns;
    w.offset_max = at.offset_ns > w.offset_max ? at.offset_ns : w.offset_max;
    w.offset_min = at.offset_ns < w.offset_min ? at.offset_ns : w.offset_min;
    if (at.extrapolated_ns > 0) {
        w.extrapolated++;
        w.extrapolated_max = at.extrapolated_ns > w.extrapolated_max ? at.extrapolated_ns : w.extrapolated_max;
        const int64_t over = at.offset_ns - at.extrapolated_ns;
        w.overrun_max = over > w.overrun_max ? over : w.overrun_max;
    }
    w.eye_err_max = std::fmax(w.eye_err_max, out.eye_error);
    w.pelvis_sum += out.pelvis_offset;
    w.pelvis_max = std::fmax(w.pelvis_max, out.pelvis_offset);
    for (float d : out.spine_bend_deg) w.spine_bend_max = std::fmax(w.spine_bend_max, d);
    for (int side = 0; side < 2; side++) {
        w.foot_err_sum[side] += out.foot_error[side];
        w.foot_err_max[side] = std::fmax(w.foot_err_max[side], out.foot_error[side]);
        if (!out.foot_reach[side]) w.foot_unreachable[side]++;
        switch (out.foot_mode[side]) {
        case br::FootMode::kPlanted: w.planted[side]++; break;
        case br::FootMode::kStep: w.stepping[side]++; break;
        }
        if (out.step_why[side] != br::StepWhy::kNone) w.steps[side][(int)out.step_why[side] - 1]++;
        if (out.foot_mode[side] == br::FootMode::kPlanted && out.foot_error[side] > 0.01f) w.planted_off[side]++;
        if (out.knee_swivel_ego_deg[side] != 0.0f) {
            w.knee_swivel_sum[side] += out.knee_swivel_ego_deg[side];
            w.knee_swivel_n[side]++;
        }
        if (out.ik[side]) {
            const float sw[2] = {out.swivel_ego_deg[side], out.swivel_posed_deg[side]};
            w.swivel_n[side]++;
            for (int k = 0; k < 2; k++) {
                w.swivel_sum[k][side] += sw[k];
                if (sw[k] < -15.0f) w.swivel_inward[k][side]++;
            }
            if (out.swivel_from_ego[side]) w.swivel_from_ego[side]++;
        }
        w.gap_sum[side] += out.leg_gap[side];
        w.gap_max[side] = std::fmax(w.gap_max[side], out.leg_gap[side]);
        const float hint = std::fabs(out.knee_hint_deg[side]);
        w.knee_hint_sum[side] += hint;
        w.knee_hint_max[side] = std::fmax(w.knee_hint_max[side], hint);
        w.slide_sum[side] += out.slide[side];
        w.slide_max[side] = std::fmax(w.slide_max[side], out.slide[side]);
    }
    if (out.gait) {
        w.gait_frames++;
        w.cycle_hz_sum += out.cycle_hz;
        w.cycle_hz_max = std::fmax(w.cycle_hz_max, out.cycle_hz);
        w.duty_sum += out.duty;
        if (out.foot_mode[0] == br::FootMode::kStep && out.foot_mode[1] == br::FootMode::kStep) w.flight_frames++;
        w.carry_sum += out.stance_carry;
        w.demand_sum += out.stance_demand;
        w.slip_sum += out.slip;
        w.slip_max = std::fmax(w.slip_max, out.slip);
        float bend = 0.0f;
        for (float d : out.spine_bend_deg) bend = std::fmax(bend, d);
        w.gait_bend_sum += bend;
        w.gait_bend_max = std::fmax(w.gait_bend_max, bend);
        w.gait_below_sum += out.hip_below_posed;
        w.gait_below_max = std::fmax(w.gait_below_max, out.hip_below_posed);
        w.stride_sum += out.stride;
        w.stride_human_sum += out.stride_human;
        w.knee_human_sum += out.swing_knee_human_deg;
        w.heel_human_sum += out.swing_heel_human;
        w.travel_sum += std::fabs(out.travel_deg);
        w.turn_sum += std::fabs(out.legs_turn_deg);
        w.turn_max = std::fmax(w.turn_max, std::fabs(out.legs_turn_deg));
        w.twist_sum += std::fabs(out.spine_twist_deg);
        w.twist_max = std::fmax(w.twist_max, std::fabs(out.spine_twist_deg));
        for (int side = 0; side < 2; side++) {
            w.hip_rot_sum[side] += out.hip_rot_deg[side];
            w.hip_rot_max[side] = std::fmax(w.hip_rot_max[side], std::fabs(out.hip_rot_deg[side]));
            w.abduct_sum[side] += out.abduct_deg[side];
            w.abduct_max[side] = std::fmax(w.abduct_max[side], std::fabs(out.abduct_deg[side]));
        }
        const float ta = std::fabs(out.travel_deg);
        const int bucket = ta < 22.5f ? 0 : ta < 67.5f ? 1 : ta < 112.5f ? 2 : ta < 157.5f ? 3 : 4;
        for (int side = 0; side < 2; side++) {
            if (!out.foot_reach[side]) w.gait_unreachable[side]++;
            const bool swinging = out.foot_mode[side] == br::FootMode::kStep;
            if (swinging) {
                if (!g_swing.on[side]) g_swing.knee[side] = g_swing.heel[side] = 0.0f;
                g_swing.knee[side] = std::fmax(g_swing.knee[side], out.knee_flex_deg[side]);
                g_swing.heel[side] = std::fmax(g_swing.heel[side], out.swing_heel[side]);
            } else if (g_swing.on[side]) {
                w.swings++;
                w.swing_knee_sum += g_swing.knee[side];
                w.swing_heel_sum += g_swing.heel[side];
                w.swing_knee_max = std::fmax(w.swing_knee_max, g_swing.knee[side]);
                w.swing_heel_max = std::fmax(w.swing_heel_max, g_swing.heel[side]);
            }
            g_swing.on[side] = swinging;
            if (out.touchdown[side]) {
                w.td_lat_sum += out.td_lateral[side];
                w.td_lat_max = std::fmax(w.td_lat_max, out.td_lateral[side]);
                w.lat_limit_sum += out.lateral_limit;
                w.prog_sum += std::fabs(out.td_progression_deg[side]);
                w.prog_max = std::fmax(w.prog_max, std::fabs(out.td_progression_deg[side]));
            }
            if (out.touchdown[side]) {
                w.touchdowns++;
                w.td_lead_sum += out.gait_lead[side];
                w.td_lead_max = std::fmax(w.td_lead_max, out.gait_lead[side]);
                w.td_toes_sum += -out.foot_pitch_deg[side];
            }
            if (out.liftoff[side]) {
                w.liftoffs++;
                w.lo_trail_sum += -out.gait_lead[side];
                w.lo_trail_max = std::fmax(w.lo_trail_max, -out.gait_lead[side]);
                w.lo_heel_sum += out.foot_pitch_deg[side];
                w.lo_heel_max = std::fmax(w.lo_heel_max, out.foot_pitch_deg[side]);
            }
            if (out.foot_mode[side] != br::FootMode::kPlanted) continue;
            w.stance_n++;
            w.dir_frames[bucket]++;
            if (out.slip > 0.01f) w.stance_slip++;  // over 1 cm/s
            if (!out.foot_reach[side]) {
                w.stance_out++;
                w.contact_err_sum += out.foot_error[side];
                w.contact_err_max = std::fmax(w.contact_err_max, out.foot_error[side]);
                w.dir_out[bucket]++;
                w.dir_err_sum[bucket] += out.foot_error[side];
            }
        }
    }
    if (!out.gait) g_swing.on[0] = g_swing.on[1] = false;  // the stepper's steps aren't gait swings
    for (int side = 0; side < 2; side++) {
        if (out.crossing_fixed[side]) w.crossing_fixed++;
    }
    if (out.posture_on) {
        // The head's heading (its forward plus its up, horizontal: stable
        // looking down), its pitch below the horizon.
        const Vec3 f = rotate(in.head.rot, Vec3{0, 0, -1}), up = rotate(in.head.rot, Vec3{0, 1, 0});
        Vec3 hd{f.x + up.x, 0.0f, f.z + up.z};
        const float hl = math::length(hd);
        if (hl > 1e-3f && scale > 0.0f) {
            hd = hd * (1.0f / hl);
            const float down = std::asin(std::fmax(-1.0f, std::fmin(1.0f, -f.y))) * (180.0f / 3.14159265f);
            Window::Lean &l = w.lean[down < kLeanBins[0] ? 0 : down < kLeanBins[1] ? 1 : 2];
            const Vec3 pel = in.joint_pos[br::kJointPelvis];
            l.n++;
            l.ego_joint += math::dot(in.joint_pos[br::kJointHead] - pel, hd);
            l.ego_eye += math::dot(in.head.pos - pel, hd);
            l.posed_eye += math::dot(out.eye - out.root, rotate(P, hd)) / scale;
            l.hmd_y += in.head.pos.y;
        }
        w.posture_n++;
        w.posture_raw_sum += out.posture_raw;
        w.posture_raw_min = std::fmin(w.posture_raw_min, out.posture_raw);
        w.posture_raw_max = std::fmax(w.posture_raw_max, out.posture_raw);
        w.posture_sum += out.posture;
        w.stand_ref_sum += out.stand_ref;
        if (out.posture < 0.999f) w.posture_bent++;
        const float below[2] = {out.hip_below_posture, out.hip_below_posed};
        for (int i = 0; i < 2; i++) {
            w.below_sum[i] += below[i];
            w.below_max[i] = std::fmax(w.below_max[i], below[i]);
        }
        w.spine_took_sum += out.spine_took;
        w.spine_took_max = std::fmax(w.spine_took_max, out.spine_took);
        w.spine_took_min = std::fmin(w.spine_took_min, out.spine_took);
        w.knees_took_sum += out.knees_took;
        w.knees_took_max = std::fmax(w.knees_took_max, out.knees_took);
        if (out.knees_took > 0.01f) w.spine_saturated++;
        for (int side = 0; side < 2; side++) {
            w.knee_flex_sum[side] += out.knee_flex_deg[side];
            w.knee_flex_max[side] = std::fmax(w.knee_flex_max[side], out.knee_flex_deg[side]);
        }
    }
    for (int side = 0; side < 2; side++) {
        if (!out.ik[side]) continue;
        const Vec3 d = out.arm_dir[side];
        const int kind = d.z > 0.8f ? 0 : std::fabs(d.x) > 0.8f ? 1 : -1;
        if (kind < 0) continue;
        auto &a = w.arm_pose[kind][side];
        a.frames++;
        if (out.arm_straight[side] > a.straight) {
            a.straight = out.arm_straight[side];
            a.flex = out.elbow_flex_deg[side];
            a.shoulder = out.shoulder_from_eye[side];
            a.collar = out.collar_disp[side];
            a.spine = 0.0f;
            for (float b : out.spine_bend_deg) a.spine = std::fmax(a.spine, b);
        }
    }
    if (out.posture_capped) w.posture_capped++;
    w.speed_sum += out.pelvis_speed;
    w.speed_max = std::fmax(w.speed_max, out.pelvis_speed);
    if (out.two_hand) {
        w.two_hand++;
        if (g_two.weight < 1.0f) w.two_hand_blend++;
        w.correction_sum += out.two_hand_correction_deg;
        w.correction_max = std::fmax(w.correction_max, out.two_hand_correction_deg);
        w.pull_sum += out.support_pull;
        w.pull_max = std::fmax(w.pull_max, out.support_pull);
        w.support_err_max = std::fmax(w.support_err_max, out.hand_error[1 - g_two.main]);
    }
    for (int side = 0; side < 2; side++) {
        if (!out.ik[side]) continue;
        w.ik[side]++;
        w.hand_err_sum[side] += out.hand_error[side];
        if (out.hand_error[side] > w.hand_err_max[side]) w.hand_err_max[side] = out.hand_error[side];
    }
    g_stage.frame = now;
    g_stage.stage_to_world = math::normalized(wq * P);
    g_stage.scale = scale;
    g_stage.head.pos = head.pos;
    g_stage.head.rot = head.rot;
    g_stage.head.flags = tracking::kValid;
    g_stage.grip[0] = located.pose[tracking::kGripLeft];
    g_stage.grip[1] = located.pose[tracking::kGripRight];

    w.last_eye_y = out.eye.y;
    w.last_hmd_y = head.pos.y;
    const Vec3 f = rotate(P, Vec3{0, 0, 1});
    w.last_yaw_deg = std::atan2(f.x, f.z) * 57.29578f;
}

bool on_view(const game::Pose &character, float *mtx, bool first_person_view)
{
    // A turn of the view pivots at the eyes (room-scale's anchor).
    if (first_person_view) room_scale::on_base_turned(g_base_rows, mtx);
    std::memcpy(g_base_rows, mtx, sizeof(g_base_rows));
    if (!first_person_view || g_posed_frame != hooks::frame_count()) return false;

    // base + the fill's HMD offset = the posed eye (world).
    const Quat wq = math::normalized({character.quat[0], character.quat[1], character.quat[2], character.quat[3]});
    const Vec3 eye_world = Vec3{character.pos[0], character.pos[1], character.pos[2]} + rotate(wq, g_eye_model);
    Quat hq;
    Vec3 hp;
    camera_table::frame_union(&hq, &hp);  // valid: this frame was posed with it
    math::store3(&mtx[12], eye_world - camera_table::union_offset(mtx, camera_table::anchored(hp)));
    w.camera++;
    body_align::on_view(hooks::frame_count(), Vec3{character.pos[0], character.pos[1], character.pos[2]}, wq, mtx);
    return true;
}

void report_window()
{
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
              "eye err max %.2f mm | foot-target err L avg %.1f max %.1f (unreachable %llu) R avg %.1f max %.1f "
              "(unreachable %llu) cm | pelvis off EgoPoser's avg %.1f max %.1f cm, spine bend max %.1f deg | "
              "hand-grip err after IK L avg %.1f max %.1f (%llu) R avg %.1f max %.1f (%llu) cm | last eye y %.2f hmd y "
              "%.2f (scale %.3f) ground y %.3f facing %.0f deg",
              bc::attached_handle(), g_attaches, g_attach_fails, g_preview ? " preview=orbit" : "",
              (unsigned long long)win.posed, (unsigned long long)win.camera, skips, win.eye_err_max * 1000.0f,
              avg(win.foot_err_sum[0], win.posed), win.foot_err_max[0] * 100.0f,
              (unsigned long long)win.foot_unreachable[0], avg(win.foot_err_sum[1], win.posed),
              win.foot_err_max[1] * 100.0f, (unsigned long long)win.foot_unreachable[1], avg(win.pelvis_sum, win.posed),
              win.pelvis_max * 100.0f, win.spine_bend_max, avg(win.hand_err_sum[0], win.ik[0]),
              win.hand_err_max[0] * 100.0f, (unsigned long long)win.ik[0], avg(win.hand_err_sum[1], win.ik[1]),
              win.hand_err_max[1] * 100.0f, (unsigned long long)win.ik[1], win.last_eye_y, win.last_hmd_y,
              win.last_scale, win.last_ground, win.last_yaw_deg);
    if (win.posed == 0) return;
    MC2VR_LOG("body: timing | hand-target age avg %.1f max %.1f ms | playback delay avg %.1f max %.1f ms | body at display "
              "time - delay: past the newest body avg %.1f "
              "min %.1f max %.1f ms, carried past it %llu frames (max %.1f ms, cap %.1f; asked beyond the cap max %.1f ms), "
              "history restarts %llu | filter: pelvis rotation change per sample raw avg %.4f filtered avg %.4f deg (%llu)",
              win.hand_age_n ? win.hand_age_sum / (double)win.hand_age_n / 1e6 : 0.0, (double)win.hand_age_max / 1e6,
              win.delay_sum / (double)win.posed / 1e6, (double)win.delay_max / 1e6, win.offset_sum / (double)win.posed / 1e6, (double)win.offset_min / 1e6, (double)win.offset_max / 1e6,
              (unsigned long long)win.extrapolated, (double)win.extrapolated_max / 1e6,
              (double)body_timing::kMaxExtrapolationNs / 1e6, (double)win.overrun_max / 1e6,
              (unsigned long long)win.body_gaps, win.pelvis_n ? win.pelvis_raw_sum / (double)win.pelvis_n : 0.0,
              win.pelvis_n ? win.pelvis_filtered_sum / (double)win.pelvis_n : 0.0, (unsigned long long)win.pelvis_n);
    {
        const double n = win.posed ? (double)win.posed : 1.0;
        auto u = [](uint64_t v) { return (unsigned long long)v; };
        MC2VR_LOG("body: feet planted/step frames L %llu/%llu (steps distance %llu turn %llu reach %llu gait %llu) R "
                  "%llu/%llu (steps distance %llu turn %llu reach %llu gait %llu) | planted slide L avg %.2f max %.2f R avg %.2f max %.2f mm | "
                  "pelvis speed avg %.2f max %.2f m/s | knee hint L avg %.1f max %.1f R avg %.1f max %.1f deg",
                  u(win.planted[0]), u(win.stepping[0]), u(win.steps[0][0]), u(win.steps[0][1]), u(win.steps[0][2]),
                  u(win.steps[0][3]), u(win.planted[1]), u(win.stepping[1]), u(win.steps[1][0]), u(win.steps[1][1]),
                  u(win.steps[1][2]), u(win.steps[1][3]),
                  win.planted[0] ? win.slide_sum[0] / (double)win.planted[0] * 1000.0 : 0.0, win.slide_max[0] * 1000.0f,
                  win.planted[1] ? win.slide_sum[1] / (double)win.planted[1] * 1000.0 : 0.0, win.slide_max[1] * 1000.0f,
                  win.speed_sum / n, win.speed_max, win.knee_hint_sum[0] / n, win.knee_hint_max[0],
                  win.knee_hint_sum[1] / n, win.knee_hint_max[1]);
        MC2VR_LOG("body: reach | planted off target L %llu R %llu frames | leg gap under the hip L avg %.1f max %.1f R avg "
                  "%.1f max %.1f cm (> 0: the straight leg can't reach the ground) | posture's offset capped by the "
                  "straight spine %llu frames",
                  u(win.planted_off[0]), u(win.planted_off[1]), win.gap_sum[0] / n * 100.0, win.gap_max[0] * 100.0f,
                  win.gap_sum[1] / n * 100.0, win.gap_max[1] * 100.0f, u(win.posture_capped));
        if (win.posture_n != 0) {
            const double np = (double)win.posture_n;
            MC2VR_LOG("body: posture | EgoPoser's pelvis height over its rest standing avg %.3f min %.3f max %.3f, "
                      "standing reference avg %.3f, applied (1 = straight legs) avg %.3f, bent %llu of %llu frames | hip below straight legs: "
                      "EgoPoser's posture avg %.1f max %.1f, posed avg %.1f max %.1f cm | spine "
                      "shortened avg %.1f max %.1f min %.1f cm (- stretched), raise left to the knees avg %.1f max %.1f cm "
                      "(%llu frames > 1 cm) | knee flexion L avg %.1f max %.1f R avg %.1f max %.1f deg",
                      win.posture_raw_sum / np, win.posture_raw_min, win.posture_raw_max, win.stand_ref_sum / np,
                      win.posture_sum / np, u(win.posture_bent), u(win.posture_n), win.below_sum[0] / np * 100.0,
                      win.below_max[0] * 100.0f, win.below_sum[1] / np * 100.0, win.below_max[1] * 100.0f,
                      win.spine_took_sum / np * 100.0,
                      win.spine_took_max * 100.0f, win.spine_took_min * 100.0f, win.knees_took_sum / np * 100.0,
                      win.knees_took_max * 100.0f, u(win.spine_saturated), win.knee_flex_sum[0] / np,
                      win.knee_flex_max[0], win.knee_flex_sum[1] / np, win.knee_flex_max[1]);
        }
        {
            char buf[3][160];
            for (int i = 0; i < 3; i++) {
                const Window::Lean &l = win.lean[i];
                const double nl = l.n != 0 ? (double)l.n : 1.0;
                std::snprintf(buf[i], sizeof(buf[i]),
                              "%llu frames, EgoPoser's behind its head joint %.1f, behind the HMD %.1f, posed "
                              "behind the eyes %.1f cm, hmd y %.2f m",
                              u(l.n), l.ego_joint / nl * 100.0, l.ego_eye / nl * 100.0, l.posed_eye / nl * 100.0,
                              l.hmd_y / nl);
            }
            MC2VR_LOG("body: lean (pelvis behind the head along its heading, player cm) | head pitch down < %.0f deg: "
                      "%s | %.0f-%.0f: %s | >= %.0f: %s",
                      kLeanBins[0], buf[0], kLeanBins[0], kLeanBins[1], buf[1], kLeanBins[1], buf[2]);
        }
        {
            // The reference pose's shoulders from its eyes (model axes: x left, y up, z forward).
            const Vec3 eye = (g_rig.ref_model_t[g_rig.bone.eye[0]] + g_rig.ref_model_t[g_rig.bone.eye[1]]) * 0.5f;
            const Vec3 rl = g_rig.ref_model_t[g_rig.bone.bicep[0]] - eye;
            const Vec3 rr = g_rig.ref_model_t[g_rig.bone.bicep[1]] - eye;
            static const char *kKind[2] = {"forward", "sideways"};
            for (int kind = 0; kind < 2; kind++) {
                const auto &L = win.arm_pose[kind][0], &R = win.arm_pose[kind][1];
                if (L.frames == 0 && R.frames == 0) continue;
                MC2VR_LOG("body: arms %s | frames L %llu R %llu | straightest (shoulder to target / arm length, 1 = "
                          "straight) L %.2f R %.2f, elbow bend there L %.0f R %.0f deg, spine bend there L %.0f R %.0f "
                          "deg | shoulder from the eyes (x left, y up, z fwd) L (%.3f, %.3f, %.3f) R (%.3f, %.3f, %.3f) "
                          "m, reference L (%.3f, %.3f, %.3f) R (%.3f, %.3f, %.3f) m | shoulder moved from rest by the "
                          "collar L %.1f R %.1f cm",
                          kKind[kind], u(L.frames), u(R.frames), L.straight, R.straight, L.flex, R.flex, L.spine,
                          R.spine, L.shoulder.x, L.shoulder.y, L.shoulder.z, R.shoulder.x, R.shoulder.y, R.shoulder.z,
                          rl.x, rl.y, rl.z, rr.x, rr.y, rr.z, L.collar * 100.0f, R.collar * 100.0f);
            }
        }
        {
            const double nl = win.swivel_n[0] ? (double)win.swivel_n[0] : 1.0;
            const double nr = win.swivel_n[1] ? (double)win.swivel_n[1] : 1.0;
            MC2VR_LOG("body: swivels (+ outward) | elbows avg EgoPoser's own L %.0f R %.0f, posed L %.0f R %.0f deg, inward "
                      "(< -15 deg) frames EgoPoser's L %llu R %llu, posed L %llu R %llu of L %llu R %llu, pole from "
                      "EgoPoser's swivel L %llu R %llu | knees: EgoPoser's own avg L %.0f R %.0f deg over its bent-leg "
                      "frames L %llu R %llu",
                      win.swivel_sum[0][0] / nl, win.swivel_sum[0][1] / nr, win.swivel_sum[1][0] / nl,
                      win.swivel_sum[1][1] / nr, u(win.swivel_inward[0][0]), u(win.swivel_inward[0][1]),
                      u(win.swivel_inward[1][0]), u(win.swivel_inward[1][1]), u(win.swivel_n[0]), u(win.swivel_n[1]),
                      u(win.swivel_from_ego[0]), u(win.swivel_from_ego[1]),
                      win.knee_swivel_n[0] ? win.knee_swivel_sum[0] / (double)win.knee_swivel_n[0] : 0.0,
                      win.knee_swivel_n[1] ? win.knee_swivel_sum[1] / (double)win.knee_swivel_n[1] : 0.0,
                      u(win.knee_swivel_n[0]), u(win.knee_swivel_n[1]));
        }
        const double g = win.gait_frames ? (double)win.gait_frames : 1.0;
        const double td = win.touchdowns ? (double)win.touchdowns : 1.0;
        const double lo = win.liftoffs ? (double)win.liftoffs : 1.0;
        const double sw = win.swings ? (double)win.swings : 1.0;
        auto dir_err = [&](int b) { return win.dir_out[b] ? win.dir_err_sum[b] / (double)win.dir_out[b] * 100.0 : 0.0; };
        MC2VR_LOG("body: gait | cycle frames %llu, frequency avg %.2f max %.2f Hz, duty avg %.2f, both feet in the air %llu "
                  "frames | stride avg %.2f m, the human gait's for the speed avg %.2f m | touchdowns %llu: ankle ahead of "
                  "the hips avg %.1f max %.1f cm, toes up avg %.0f deg | lift-offs %llu: ankle behind the hips avg %.1f "
                  "max %.1f cm, heel lifted avg %.0f max %.0f deg | standing foot-frames beyond reach %llu of %llu, "
                  "contact error avg %.1f max %.1f cm | stance travel per step planned avg %.1f, in exact contact avg "
                  "%.1f cm | landings kept from crossing %llu | slip avg %.2f max %.2f m/s, standing foot-frames "
                  "slipping %llu | hip below straight legs avg %.1f max %.1f cm | spine bend avg %.1f max %.1f deg | "
                  "unreachable L %llu R %llu",
                  u(win.gait_frames), win.cycle_hz_sum / g, win.cycle_hz_max, win.duty_sum / g, u(win.flight_frames),
                  win.stride_sum / g, win.stride_human_sum / g, u(win.touchdowns), win.td_lead_sum / td * 100.0,
                  win.touchdowns ? win.td_lead_max * 100.0f : 0.0f, win.td_toes_sum / td, u(win.liftoffs),
                  win.lo_trail_sum / lo * 100.0, win.liftoffs ? win.lo_trail_max * 100.0f : 0.0f, win.lo_heel_sum / lo,
                  win.liftoffs ? win.lo_heel_max : 0.0f, u(win.stance_out), u(win.stance_n),
                  win.stance_out ? win.contact_err_sum / (double)win.stance_out * 100.0 : 0.0,
                  win.contact_err_max * 100.0f, win.demand_sum / g * 100.0, win.carry_sum / g * 100.0,
                  u(win.crossing_fixed), win.slip_sum / g, win.slip_max, u(win.stance_slip),
                  win.gait_below_sum / g * 100.0, win.gait_frames ? win.gait_below_max * 100.0f : 0.0f,
                  win.gait_bend_sum / g, win.gait_bend_max, u(win.gait_unreachable[0]), u(win.gait_unreachable[1]));
        MC2VR_LOG("body: gait swing | swings %llu: peak knee flexion avg %.0f max %.0f deg (human %.0f), heel "
                  "height avg %.1f max %.1f cm (human %.1f) | travel from the facing avg %.0f deg, legs' turn at the hips "
                  "avg %.0f max %.0f, hip rotation L avg %.0f max %.0f R %.0f/%.0f, abduction L %.0f/%.0f R %.0f/%.0f, "
                  "spine twist avg %.1f max %.1f deg | touchdowns across the legs from the hip avg %.1f max %.1f cm "
                  "(abduction reach %.1f), foot from travel avg %.0f max %.0f deg | contact error by travel (fwd/diag/side/back-diag/back) %.1f/%.1f/%.1f/%.1f/%.1f cm over "
                  "standing frames %llu/%llu/%llu/%llu/%llu (out of reach %llu/%llu/%llu/%llu/%llu)",
                  u(win.swings), win.swing_knee_sum / sw, win.swing_knee_max, win.knee_human_sum / g,
                  win.swing_heel_sum / sw * 100.0, win.swing_heel_max * 100.0f, win.heel_human_sum / g * 100.0,
                  win.travel_sum / g, win.turn_sum / g, win.turn_max, win.hip_rot_sum[0] / g, win.hip_rot_max[0],
                  win.hip_rot_sum[1] / g, win.hip_rot_max[1], win.abduct_sum[0] / g, win.abduct_max[0],
                  win.abduct_sum[1] / g, win.abduct_max[1], win.twist_sum / g, win.twist_max,
                  win.td_lat_sum / td * 100.0, win.touchdowns ? win.td_lat_max * 100.0f : 0.0f,
                  win.lat_limit_sum / td * 100.0, win.prog_sum / td, win.prog_max, dir_err(0),
                  dir_err(1), dir_err(2), dir_err(3), dir_err(4), u(win.dir_frames[0]), u(win.dir_frames[1]),
                  u(win.dir_frames[2]), u(win.dir_frames[3]), u(win.dir_frames[4]), u(win.dir_out[0]),
                  u(win.dir_out[1]), u(win.dir_out[2]), u(win.dir_out[3]), u(win.dir_out[4]));
    }
    body_align::report_window();
    if (win.two_hand == 0) return;
    MC2VR_LOG("body: two-hand grip frames %llu (blending %llu) | main-hand aim correction avg %.1f max %.1f deg | "
              "support pin from its tracked palm avg %.1f max %.1f cm | support hand err after IK max %.1f cm",
              (unsigned long long)win.two_hand, (unsigned long long)win.two_hand_blend,
              win.correction_sum / (double)win.two_hand, win.correction_max,
              win.pull_sum / (double)win.two_hand * 100.0, win.pull_max * 100.0f, win.support_err_max * 100.0f);
}

} // namespace mc2vr::full_body
