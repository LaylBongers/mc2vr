// CamHuman_Update — see cam_human_update.hpp.
// Follows the original (0x0071dd80-0x0071e70f) block by block in its float
// operation order (scalar SSE; the x87 blocks as long double). The comments
// name the original's stack slots ([S+x], ESP after the prologue) where a
// value lives in one. The VR call is marked "VR:".

#include "reimpl/camera/cam_human_update.hpp"

#include <bit>
#include <cmath>
#include <cstring>

#include "debug/skeleton_dump.hpp"
#include "game/camera.hpp"
#include "game/global.hpp"
#include "game/view_context.hpp"
#include "vr/first_person.hpp"
#include "vr/full_body.hpp"
#include "vr/render_size.hpp"

namespace mc2vr::reimpl {

namespace {

using namespace game;
namespace ch = game::cam_human;
namespace pa = game::physics_actor;

// The original's constants (.rdata).
constexpr float kOne = 1.0f;                                   // [0x00b9b664]
constexpr float kOneThird = std::bit_cast<float>(0x3eaaaaabu); // [0x00beb16c]
constexpr float kYawDeadZone = std::bit_cast<float>(0x38d1b717u); // [0x00b977f8] 1e-4
constexpr float kTen = 10.0f;                                  // [0x00b9c174]
constexpr float kThree = 3.0f;                                 // [0x00ba8990]
constexpr float kPi = std::bit_cast<float>(0x40490fdbu);       // [0x00b9285c]
constexpr float kNegZero = -0.0f;                              // [0x00bea764]
constexpr float kFifty = 50.0f;                                // [0x00b984ac]
constexpr float kActorTimerReset = std::bit_cast<float>(0x4039999au); // [0x00beab94] 2.9
constexpr float kHalf = 0.5f;                                  // [0x00bbb98c]
constexpr float kStickThreshold = std::bit_cast<float>(0x3dcccccdu); // [0x00b92b58] 0.1
constexpr float kQuarter = 0.25f;                              // [0x00bbc7dc]

// VR: the normalized pitch at rest (level look input), held while the HMD is in use.
constexpr float kPitchRest = 0.5f;

// The original's .data values (statically initialized or set at startup; read
// where the original reads them).
using g_Const_TwoPi = Global<float, 0x00dfbb90u>;
using g_Const_InvTwoPi = Global<float, 0x017d30b8u>;
using g_Vec3_UnitY = GlobalArray<float, 0x00dfbb9cu, 3>;
using DAT_0198cac4 = Global<float, 0x0198cac4u>;  // pivot z per unit of the actor-mode blend (0 seen)
using DAT_00dfcb60 = Global<float, 0x00dfcb60u>;  // offset decay rate (6.0)
using DAT_00dfcddc = Global<float, 0x00dfcddc>;   // scaled down while the camera has an actor (0.95 initially)

template <class T>
T &at(uint8_t *base, uintptr_t off)
{
    return *reinterpret_cast<T *>(base + off);
}

float *floats(uint8_t *base, uintptr_t off) { return reinterpret_cast<float *>(base + off); }

// [0, 1] clamp as the original writes it (comiss 0 > x, then x > 1; NaN passes).
float clamp01(float x)
{
    if (0.0f > x) return 0.0f;
    if (x > kOne) return kOne;
    return x;
}

// x87 FPATAN: atan(y / x) in the quadrant of (x, y), at the current precision.
long double fpatan(long double y, long double x)
{
    long double r;
    asm("fpatan" : "=t"(r) : "0"(x), "u"(y) : "st(1)");
    return r;
}

float atan2f_d(float y, float x) { return (float)std::atan2((double)y, (double)x); }

// What the shared part of the update hands the view branches.
struct Inputs {
    Pose pose;              // [S+0x80]
    uint8_t *actor;         // [S+0x24], later EDI: the target's physics actor, if it is the on-foot kind
    bool actor_mode;        // [S+0x17]
    uint32_t c7b0;          // [S+0x18]
    const float *block;     // [S+0x50]: FUN_0071c1d0's block
    float af30;             // [S+0x4c]
    float yaw_delta;        // [S+0x18]
    float pitch_delta;      // [S+0x1c]
    float blend;            // [S+0x20]: the actor mode's ramp, [0, 1] over 3 s
    bool level;             // VR: the HMD is in use, so the camera doesn't pitch (the head does)
};

// Yaw from the look input, past its dead zone.
void apply_yaw_input(uint8_t *self, float yaw_delta)
{
    if (std::fabs(yaw_delta) > kYawDeadZone) {
        at<float>(self, ch::kYaw) = at<float>(self, ch::kYaw) + yaw_delta;
    }
}

// Wrap the yaw to [-pi, pi) (x87).
void wrap_yaw(uint8_t *self)
{
    const float yaw = at<float>(self, ch::kYaw);  // [S+0x1c]
    const long double turns = Float_Floor((yaw + kPi) * g_Const_InvTwoPi::get());
    at<float>(self, ch::kYaw) = (float)((long double)yaw - turns * (long double)g_Const_TwoPi::get());
}

// The camera's two tuning curves over normalized pitch: the pivot (in the
// character's frame, before the yaw) and the look-at point.
void eval_curves(uint8_t *self, float pitch, float pivot[3], float look[3])
{
    FUN_0070cda0(pitch, floats(self, ch::kPivotCurve), floats(self, ch::kPivotCurve + 0xc),
                 floats(self, ch::kPivotCurve + 0x18), pivot);
    FUN_0070cda0(pitch, floats(self, ch::kLookCurve), floats(self, ch::kLookCurve + 0xc),
                 floats(self, ch::kLookCurve + 0x18), look);
}

// The view's pitch angle: from the pivot toward the look-at point.
float curve_view_pitch(const float pivot[3], const float look[3])
{
    return kNegZero - atan2f_d(pivot[1] - look[1], pivot[2] - look[2]);
}

// RotationX(-view pitch) * RotationY(heading + pi) into mtx.
void view_rotation(float *mtx, float view_pitch, float heading)
{
    D3DXMatrixRotationX(mtx, kNegZero - view_pitch);
    float heading_mtx[16];  // [S+0x120]
    D3DXMatrixMultiply(mtx, mtx, D3DXMatrixRotationY(heading_mtx, heading + kPi));
}

void step_actor_timer(uint8_t *self, const uint8_t *actor, float dt)
{
    if (actor != nullptr) {
        const float timer = at<uint32_t>(const_cast<uint8_t *>(actor), pa::kState) == 1
                                ? kActorTimerReset
                                : at<float>(self, ch::kActorTimer) - dt;
        at<float>(self, ch::kActorTimer) = timer;
        DAT_00dfcddc::set(clamp01(timer * kHalf) * DAT_00dfcddc::get());
    }
}

// The stock third-person view: the original's camera, block by block.
void orbit_view(uint8_t *self, float dt, const Inputs &in, float *mtx)
{
    uint8_t *const actor = in.actor;
    const float blend = in.blend;

    // Yaw and pitch from the look input; outside the actor's mode the camera
    // also realigns itself (FUN_0071d1e0); in it, the yaw turns toward the
    // actor's aim target while there is no yaw input.
    float pitch;
    if (!in.actor_mode) {
        FUN_0071d1e0(self, in.c7b0, in.block, &in.pose, in.af30);
        apply_yaw_input(self, in.yaw_delta);
        pitch = clamp01(at<float>(self, ch::kPitch) + in.pitch_delta);
    } else {
        if (std::fabs(in.yaw_delta) > kYawDeadZone) {
            at<float>(self, ch::kYaw) = at<float>(self, ch::kYaw) + in.yaw_delta;
        } else {
            const float *const to = floats(actor, pa::kAimTarget);  // [S+0x34]
            const float *const from = floats(actor, pa::kAimFrom);  // [S+0x28]
            const float dx = to[0] - from[0];
            const float dz = to[2] - from[2];
            if (dx * dx + dz * dz > kTen) {
                const float rate = dt * kThree;
                const float heading = atan2f_d(dx, dz);
                at<float>(self, ch::kYaw) = Angle_LerpWrapped(heading, at<float>(self, ch::kYaw), rate);
            }
        }
        const float cur = at<float>(self, ch::kPitch);  // [S+0x1c]
        float lo = blend;                               // [S+0x18]
        if (cur > lo) {
            lo = cur;
        }
        pitch = FUN_0071bc30(lo, lo, cur, dt);
    }
    if (in.level) {
        pitch = kPitchRest;  // VR: no pitch from input or the camera's own turns
    }
    at<float>(self, ch::kPitch) = pitch;
    wrap_yaw(self);

    // The character's position (the rotation of its pose is computed but unused).
    float quat[4];  // [S+0x50]
    float pose_mtx[16];  // [S+0xe0]
    D3DXMatrixRotationQuaternion(pose_mtx, D3DXQuaternionNormalize(quat, in.pose.quat));
    pose_mtx[12] = in.pose.pos[0];
    pose_mtx[13] = in.pose.pos[1];
    pose_mtx[14] = in.pose.pos[2];
    pose_mtx[15] = kOne;
    const float pos[3] = {pose_mtx[12], pose_mtx[13], pose_mtx[14]};  // [S+0x34]

    // The pivot, pushed back in the actor's mode, turned by the yaw; the
    // heading is its direction from the character.
    float yaw_mtx[16];  // [S+0x160]
    D3DXMatrixRotationY(yaw_mtx, at<float>(self, ch::kYaw) + kPi);
    float pivot[3];  // [S+0x40]
    float look[3];   // [S+0x50]
    eval_curves(self, at<float>(self, ch::kPitch), pivot, look);
    pivot[2] = pivot[2] + DAT_0198cac4::get() * blend;
    float offset[3];  // [S+0x50]
    D3DXVec3TransformNormal(offset, pivot, yaw_mtx);
    float cam[3];  // [S+0x28]
    cam[1] = pos[1] + offset[1];
    cam[0] = offset[0] + pos[0];
    cam[2] = pos[2] + offset[2];
    const float heading = atan2f_d(cam[0] - pos[0], cam[2] - pos[2]);  // [S+0x24]

    // The view pitch, in the actor's mode blended toward the aim target.
    float view_pitch = curve_view_pitch(pivot, look);  // [S+0x18]
    if (in.level) {
        view_pitch = 0.0f;  // VR: a level camera; the HMD adds the head's pitch
    } else if (in.actor_mode) {
        const float *const to = floats(actor, pa::kAimTarget);  // [S+0x34]
        const float *const up = g_Vec3_UnitY::data();
        const float dx = to[0] - cam[0];  // [S+0x50]
        const float dz = to[2] - cam[2];  // [S+0x58]
        long double t = ((long double)to[1] - (long double)cam[1]) * (long double)up[1];
        t = t + (long double)dz * (long double)up[2];
        t = t + (long double)dx * (long double)up[0];
        const float rise = (float)t;  // [S+0x1c]
        const long double run = Float_Sqrt(dx * dx + dz * dz);
        const float w = clamp01(blend * kFifty);
        const float aim_pitch = (float)fpatan(rise, run);  // [S+0x1c]
        view_pitch = (aim_pitch - view_pitch) * w + view_pitch;
    }
    view_rotation(mtx, view_pitch, heading);

    // The decaying offset.
    const float k = clamp01(dt * DAT_00dfcb60::get());
    float *const off = floats(self, ch::kOffsetSmooth);
    const float d0 = (kNegZero - off[0]) * k;
    const float o1 = (kNegZero - off[1]) * k + off[1];
    const float o2 = (kNegZero - off[2]) * k + off[2];
    const float o0 = off[0] + d0;
    cam[0] = cam[0] + o0;
    cam[1] = o1 + cam[1];
    cam[2] = o2 + cam[2];
    off[0] = o0;
    off[1] = o1;
    off[2] = o2;

    step_actor_timer(self, actor, dt);

    // The height, smoothed.
    uint8_t *const smoother = self + ch::kHeightSmooth;
    at<float>(smoother, 0) = 0.0f;
    at<float>(smoother, 4) = 0.0f;
    at<float>(smoother, 8) = 0.0f;
    FUN_0070d5c0(smoother, cam[1], dt);
    mtx[13] = at<float>(smoother, 0x10);
    mtx[14] = cam[2];
    mtx[12] = cam[0];
    mtx[15] = kOne;

    CamHuman_ApplyAimSway(self, actor, mtx);
}

// VR: the first-person view (docs/first_person.md). The camera is the
// character's eyes, so everything that only places the orbit camera doesn't
// run: the boom offset, the height smoothing, the aim sway (it would move the
// view without the head moving), and the camera's own turns (the realignment
// and the actor mode's turn toward its aim target: the view never rotates
// without the player's input). The obstruction pass is off (see the caller).
void first_person_view(uint8_t *self, float dt, const Inputs &in, float *mtx)
{
    apply_yaw_input(self, in.yaw_delta);
    at<float>(self, ch::kPitch) = in.level ? kPitchRest : clamp01(at<float>(self, ch::kPitch) + in.pitch_delta);
    wrap_yaw(self);

    // Orientation from the camera's own tuning: the pitch range of its curves
    // (without the actor mode's push), and the heading the orbit is measured
    // in, without the pivot's sideways (shoulder) offset.
    float pivot[3], look[3];
    eval_curves(self, at<float>(self, ch::kPitch), pivot, look);
    float yaw_mtx[16];
    D3DXMatrixRotationY(yaw_mtx, at<float>(self, ch::kYaw) + kPi);
    const float behind[3] = {0.0f, 0.0f, pivot[2]};
    float dir[3];
    D3DXVec3TransformNormal(dir, behind, yaw_mtx);
    const float heading = (dir[0] != 0.0f || dir[2] != 0.0f) ? atan2f_d(dir[0], dir[2]) : at<float>(self, ch::kYaw);
    view_rotation(mtx, in.level ? 0.0f : curve_view_pitch(pivot, look), heading);

    step_actor_timer(self, in.actor, dt);

    // VR: the eye. With the tracked body posed this frame, the camera base goes
    // where base + the HMD's render-side offset = the posed eyes (full_body);
    // otherwise the stock first-person eye point.
    if (!full_body::on_view(in.pose, mtx, true)) {
        first_person::eye_position(in.pose.pos, mtx, &mtx[12]);
    }
    mtx[15] = kOne;
}

} // namespace

void CamHuman_Update(uint8_t *self, float dt)
{
    Inputs in;
    if (!PoseStore_GetPoseByHandle(at<uint32_t>(self, ch::kTargetHandle), &in.pose)) {
        return;
    }
    skeleton_dump::observe_target(at<uint32_t>(self, ch::kTargetHandle));  // debug tap (off by default)

    in.actor = nullptr;
    if (uint8_t **rec = ComponentStore_Find(reinterpret_cast<void *>(g_CompType_PhysicsActor),
                                            at<uint32_t>(self, ch::kTargetHandle))) {
        uint8_t *const a = *rec;
        if (a != nullptr && PhysicsActor_GetKind(a) == 1) {
            in.actor = a;
        }
    }
    full_body::on_camera_target(at<uint32_t>(self, ch::kTargetHandle), in.actor != nullptr);  // VR: the body's writer
    in.actor_mode = in.actor != nullptr && at<uint8_t>(in.actor, pa::kAimMode) != 0;
    const uint32_t state4 = in.actor != nullptr && at<uint32_t>(in.actor, pa::kState) == 4;  // [S+0x20] (byte)

    // Aim mode just turned on: the mode time restarts.
    const uint8_t aim = at<uint8_t>(self, ch::kAimMode);
    const float mode_time =
        (at<uint8_t>(self, ch::kAimModePrev) != aim && aim != 0) ? 0.0f : at<float>(self, ch::kModeTime) + dt;
    at<float>(self, ch::kModeTime) = mode_time;

    in.c7b0 = FUN_0071c7b0(self, &in.pose);
    float block[12];                                  // [S+0x50]
    const float *const target = FUN_0071c1d0(self, block, state4);
    in.block = block;
    float smoothed[12];                               // [S+0x120]
    const float *const blended = FUN_0071c360(target, floats(self, ch::kOffsetBlend), smoothed, dt);
    std::memcpy(self + ch::kOffsetBlend, blended, sizeof(smoothed));
    FUN_0071bf70(self);
    in.af30 = FUN_0071af30(self, dt);

    // Zeroed by the callee.
    CamHuman_ComputeLookDeltas(self, dt, in.c7b0, &in.pose, &in.yaw_delta, &in.pitch_delta);

    if (in.actor_mode) {
        at<float>(self, ch::kActorModeTime) = at<float>(self, ch::kActorModeTime) + dt;
    } else {
        at<float>(self, ch::kActorModeTime) = 0.0f;
    }
    in.blend = clamp01(at<float>(self, ch::kActorModeTime) * kOneThird);
    in.level = render_size::hmd_in_use();

    // The view: the stock orbit, or (VR) first person. Like CamCar_Update's
    // in-car view, first person turns the obstruction pass off (Cam_Update
    // slot 15, the pull-in and near-plane clearance); CamHuman's constructor
    // sets it on and nothing else writes it, so the orbit leaves it alone.
    float mtx[16];  // [S+0xa0]: the camera matrix (rows = axes, translation +0x30)
    // VR: body_preview=orbit keeps the orbit while the body is posed from the trackers.
    const float near_before = at<float>(self, ch::kNear);  // TEMPORARY near-plane probe
    if (first_person::enabled() && !full_body::preview()) {
        at<uint8_t>(self, ch::kObstruction) = 0;
        at<float>(self, ch::kNear) = first_person::kNearPlane;  // the own body must not be clipped
        first_person_view(self, dt, in, mtx);
    } else {
        orbit_view(self, dt, in, mtx);
        full_body::on_view(in.pose, mtx, false);  // VR: the facing base for the orbit preview
    }

    if (at<uint8_t>(self, ch::kStickUsed) == 0) {
        const float sy = at<float>(self, ch::kLookStick + 4);
        const float sx = at<float>(self, ch::kLookStick);
        if (sy * sy > kStickThreshold || sx * sx > kStickThreshold) {
            at<uint8_t>(self, ch::kStickUsed) = 1;
        }
    }

    // The working pose (Pose_Copy: the serial becomes max(old, 1) + 1).
    Pose working;  // [S+0x50]
    working.pos[0] = mtx[12];
    working.pos[1] = mtx[13];
    working.pos[2] = mtx[14];
    working.serial = 1;
    FUN_00823400(mtx, working.quat);
    std::memcpy(self + ch::kWorkingPos, working.pos, sizeof(working.pos));
    std::memcpy(self + ch::kWorkingQuat, working.quat, sizeof(working.quat));
    const uint32_t serial = at<uint32_t>(self, ch::kWorkingSerial);
    at<uint32_t>(self, ch::kWorkingSerial) = (serial > working.serial ? serial : working.serial) + 1;

    const float scale = at<uint8_t>(self, ch::kAimMode) ? kQuarter : kOne;
    at<float>(self, ch::kPairOut) = at<float>(self, ch::kPair) * scale;
    at<float>(self, ch::kPairOut + 4) = at<float>(self, ch::kPair + 4) * scale;
    Cam_Update(self, dt);
    first_person::note_near(self, near_before, at<float>(self, ch::kNear));  // TEMPORARY near-plane probe

    at<uint8_t>(self, ch::kAimModePrev) = at<uint8_t>(self, ch::kAimMode);
    at<uint8_t>(self, ch::kAimFlag) = 0;
    at<uint8_t>(self, ch::kFlag99c) = 0;
    at<float>(self, ch::kLastAf30) = in.af30;
}

} // namespace mc2vr::reimpl
