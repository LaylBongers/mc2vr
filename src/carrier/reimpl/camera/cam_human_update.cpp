// CamHuman_Update — see cam_human_update.hpp.
// Follows the original (0x0071dd80-0x0071e70f) block by block (scalar SSE;
// the x87 blocks as long double). The VR parts are marked "VR:".

#include "reimpl/camera/cam_human_update.hpp"

#include <bit>
#include <cmath>
#include <cstring>

#include "debug/skeleton_dump.hpp"
#include "debug/pose_tear.hpp"
#include "game/camera.hpp"
#include "game/global.hpp"
#include "game/view_context.hpp"
#include "vr/controls.hpp"
#include "vr/first_person.hpp"
#include "vr/full_body.hpp"
#include "vr/head_hide.hpp"
#include "vr/render_size.hpp"

namespace mc2vr::reimpl {

namespace {

using namespace game;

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
    Pose pose;
    PhysicsActor *actor;    // the target's physics actor, if it is the on-foot kind
    bool actor_mode;
    uint32_t lock_target;   // CamHuman_FindLockTarget: the camera's lock target (a pose handle, 0 = none)
    const float *block;     // FUN_0071c1d0's block
    float af30;
    float yaw_delta;
    float pitch_delta;
    float blend;            // the actor mode's ramp, [0, 1] over 3 s
    bool level;             // VR: the HMD is in use, so the camera doesn't pitch (the head does)
};

// Yaw from the look input, past its dead zone.
void apply_yaw_input(CamHuman *self, float yaw_delta)
{
    if (std::fabs(yaw_delta) > kYawDeadZone) {
        self->yaw = self->yaw + yaw_delta;
    }
}

// Wrap the yaw to [-pi, pi) (x87).
void wrap_yaw(CamHuman *self)
{
    const float yaw = self->yaw;
    const long double turns = Float_Floor((yaw + kPi) * g_Const_InvTwoPi::get());
    self->yaw = (float)((long double)yaw - turns * (long double)g_Const_TwoPi::get());
}

// The camera's two tuning curves over normalized pitch: the pivot (in the
// character's frame, before the yaw) and the look-at point.
void eval_curves(CamHuman *self, float pitch, float pivot[3], float look[3])
{
    FUN_0070cda0(pitch, self->pivot_curve[0], self->pivot_curve[1],
                 self->pivot_curve[2], pivot);
    FUN_0070cda0(pitch, self->look_curve[0], self->look_curve[1],
                 self->look_curve[2], look);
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
    float heading_mtx[16];
    D3DXMatrixMultiply(mtx, mtx, D3DXMatrixRotationY(heading_mtx, heading + kPi));
}

void step_actor_timer(CamHuman *self, const PhysicsActor *actor, float dt)
{
    if (actor != nullptr) {
        const float timer = actor->state == 1
                                ? kActorTimerReset
                                : self->actor_timer - dt;
        self->actor_timer = timer;
        DAT_00dfcddc::set(clamp01(timer * kHalf) * DAT_00dfcddc::get());
    }
}

// The stock third-person view: the original's camera, block by block.
void orbit_view(CamHuman *self, float dt, const Inputs &in, float *mtx)
{
    PhysicsActor *const actor = in.actor;
    const float blend = in.blend;

    // Yaw and pitch from the look input; outside the actor's mode the camera
    // also realigns itself (FUN_0071d1e0); in it, the yaw turns toward the
    // actor's aim target while there is no yaw input.
    float pitch;
    if (!in.actor_mode) {
        FUN_0071d1e0(self, in.lock_target, in.block, &in.pose, in.af30);
        apply_yaw_input(self, in.yaw_delta);
        pitch = clamp01(self->pitch + in.pitch_delta);
    } else {
        if (std::fabs(in.yaw_delta) > kYawDeadZone) {
            self->yaw = self->yaw + in.yaw_delta;
        } else {
            const float *const to = actor->aim_target;
            const float *const from = actor->aim_from;
            const float dx = to[0] - from[0];
            const float dz = to[2] - from[2];
            if (dx * dx + dz * dz > kTen) {
                const float rate = dt * kThree;
                const float heading = atan2f_d(dx, dz);
                self->yaw = Angle_LerpWrapped(heading, self->yaw, rate);
            }
        }
        const float cur = self->pitch;
        float lo = blend;
        if (cur > lo) {
            lo = cur;
        }
        pitch = FUN_0071bc30(lo, lo, cur, dt);
    }
    if (in.level) {
        pitch = kPitchRest;  // VR: no pitch from input or the camera's own turns
    }
    self->pitch = pitch;
    wrap_yaw(self);

    // The character's position (the rotation of its pose is computed but unused).
    float quat[4];
    float pose_mtx[16];
    D3DXMatrixRotationQuaternion(pose_mtx, D3DXQuaternionNormalize(quat, in.pose.quat));
    pose_mtx[12] = in.pose.pos[0];
    pose_mtx[13] = in.pose.pos[1];
    pose_mtx[14] = in.pose.pos[2];
    pose_mtx[15] = kOne;
    const float pos[3] = {pose_mtx[12], pose_mtx[13], pose_mtx[14]};

    // The pivot, pushed back in the actor's mode, turned by the yaw; the
    // heading is its direction from the character.
    float yaw_mtx[16];
    D3DXMatrixRotationY(yaw_mtx, self->yaw + kPi);
    float pivot[3];
    float look[3];
    eval_curves(self, self->pitch, pivot, look);
    pivot[2] = pivot[2] + DAT_0198cac4::get() * blend;
    float offset[3];
    D3DXVec3TransformNormal(offset, pivot, yaw_mtx);
    float cam[3];
    cam[1] = pos[1] + offset[1];
    cam[0] = offset[0] + pos[0];
    cam[2] = pos[2] + offset[2];
    const float heading = atan2f_d(cam[0] - pos[0], cam[2] - pos[2]);

    // The view pitch, in the actor's mode blended toward the aim target.
    float view_pitch = curve_view_pitch(pivot, look);
    if (in.level) {
        view_pitch = 0.0f;  // VR: a level camera; the HMD adds the head's pitch
    } else if (in.actor_mode) {
        const float *const to = actor->aim_target;
        const float *const up = g_Vec3_UnitY::data();
        const float dx = to[0] - cam[0];
        const float dz = to[2] - cam[2];
        long double t = ((long double)to[1] - (long double)cam[1]) * (long double)up[1];
        t = t + (long double)dz * (long double)up[2];
        t = t + (long double)dx * (long double)up[0];
        const float rise = (float)t;
        const long double run = Float_Sqrt(dx * dx + dz * dz);
        const float w = clamp01(blend * kFifty);
        const float aim_pitch = (float)fpatan(rise, run);
        view_pitch = (aim_pitch - view_pitch) * w + view_pitch;
    }
    view_rotation(mtx, view_pitch, heading);

    // The decaying offset.
    const float k = clamp01(dt * DAT_00dfcb60::get());
    float *const off = self->offset_smooth;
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
    self->height.state[0] = self->height.state[1] = self->height.state[2] = 0.0f;
    FUN_0070d5c0(&self->height, cam[1], dt);
    mtx[13] = self->height.value;
    mtx[14] = cam[2];
    mtx[12] = cam[0];
    mtx[15] = kOne;

    CamHuman_ApplyAimSway(self, actor, mtx);
}

// VR: the look assist the first-person view turned off (see CamHuman_Update):
// the yaw between the view's forward (row 2) and the lock target, as seen from
// the character, which the stock pull would have worked against.
void report_suppressed_assist(const Inputs &in, const float *mtx)
{
    Pose target;
    if (in.lock_target == 0 || !PoseStore_GetPoseByHandle(in.lock_target, &target)) {
        first_person::on_look_assist(false, 0.0f);
        return;
    }
    const float dx = target.pos[0] - in.pose.pos[0];
    const float dz = target.pos[2] - in.pose.pos[2];
    const float fx = mtx[8], fz = mtx[10];
    const float off = std::atan2(fx * dz - fz * dx, fx * dx + fz * dz);
    first_person::on_look_assist(true, std::fabs(off) * (180.0f / kPi));
}

// VR: the first-person view (docs/first_person_camera.md). The camera is the
// character's eyes, so everything that only places the orbit camera doesn't
// run: the boom offset, the height smoothing, the aim sway (it would move the
// view without the head moving), and the camera's own turns (the realignment
// and the actor mode's turn toward its aim target: the view never rotates
// without the player's input). The obstruction pass is off (see the caller).
void first_person_view(CamHuman *self, float dt, const Inputs &in, float *mtx)
{
    apply_yaw_input(self, in.yaw_delta);
    // VR: snap turn (the controllers' turn command, vr/controls). The view's
    // base turns; the HMD rides on it, and the body follows the view.
    self->yaw = self->yaw + controls::take_snap_turn();
    self->pitch = in.level ? kPitchRest : clamp01(self->pitch + in.pitch_delta);
    wrap_yaw(self);

    // Orientation from the camera's own tuning: the pitch range of its curves
    // (without the actor mode's push), and the heading the orbit is measured
    // in, without the pivot's sideways (shoulder) offset.
    float pivot[3], look[3];
    eval_curves(self, self->pitch, pivot, look);
    float yaw_mtx[16];
    D3DXMatrixRotationY(yaw_mtx, self->yaw + kPi);
    const float behind[3] = {0.0f, 0.0f, pivot[2]};
    float dir[3];
    D3DXVec3TransformNormal(dir, behind, yaw_mtx);
    const float heading = (dir[0] != 0.0f || dir[2] != 0.0f) ? atan2f_d(dir[0], dir[2]) : self->yaw;
    view_rotation(mtx, in.level ? 0.0f : curve_view_pitch(pivot, look), heading);
    report_suppressed_assist(in, mtx);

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

void CamHuman_Update(CamHuman *self, float dt)
{
    Inputs in;
    if (!PoseStore_GetPoseByHandle(self->cam.target_handle, &in.pose)) {
        return;
    }
    skeleton_dump::observe_target(self->cam.target_handle);  // debug tap (off by default)
    pose_tear::observe_target(self->cam.target_handle);      // debug tap (off by default)

    in.actor = nullptr;
    if (PhysicsActor **rec = ComponentStore_Find(reinterpret_cast<void *>(g_CompType_PhysicsActor),
                                            self->cam.target_handle)) {
        PhysicsActor *const a = *rec;
        if (a != nullptr && PhysicsActor_GetKind(a) == 1) {
            in.actor = a;
        }
    }
    full_body::on_camera_target(self->cam.target_handle, in.actor != nullptr);  // VR: the body's writer
    in.actor_mode = in.actor != nullptr && in.actor->aim_mode != 0;
    const uint32_t state4 = in.actor != nullptr && in.actor->state == 4;

    // Aim mode just turned on: the mode time restarts.
    const uint8_t aim = self->aim_mode;
    const float mode_time =
        (self->aim_mode_prev != aim && aim != 0) ? 0.0f : self->mode_time + dt;
    self->mode_time = mode_time;

    in.lock_target = CamHuman_FindLockTarget(self, &in.pose);
    float block[12];
    const float *const target = FUN_0071c1d0(self, block, state4);
    in.block = block;
    float smoothed[12];
    const float *const blended = FUN_0071c360(target, self->blend_block, smoothed, dt);
    std::memcpy(self->blend_block, blended, sizeof(self->blend_block));
    FUN_0071bf70(self);
    in.af30 = FUN_0071af30(self, dt);

    // VR: no look assist in first person: the look is the player's alone.
    // The lock target is the callee's only assist input; with one, the look
    // rate eases to 0.8 (aim friction, +0x760, CamHuman_StepLookFriction),
    // the stick's turn acceleration is damped (LookAccel_Step), and the yaw
    // is pulled back toward the target when the view moves off it
    // (CamHuman_ApplyYawAssist -> LookAssist_YawPull). 0 is the stock "no
    // lock target" input (CamHuman_FindLockTarget returns it whenever nothing
    // is locked): all three take their untargeted branch. The lock target
    // stays for the orbit's realignment (FUN_0071d1e0) and the report.
    const bool fp_view = !full_body::preview();
    const uint32_t look_target = fp_view ? 0u : in.lock_target;
    // Zeroed by the callee.
    CamHuman_ComputeLookDeltas(self, dt, look_target, &in.pose, &in.yaw_delta, &in.pitch_delta);

    if (in.actor_mode) {
        self->actor_mode_time = self->actor_mode_time + dt;
    } else {
        self->actor_mode_time = 0.0f;
    }
    in.blend = clamp01(self->actor_mode_time * kOneThird);
    in.level = render_size::hmd_in_use();

    // The view: the stock orbit, or (VR) first person. Like CamCar_Update's
    // in-car view, first person turns the obstruction pass off (Cam_Update
    // slot 15, the pull-in and near-plane clearance); CamHuman's constructor
    // sets it on and nothing else writes it, so the orbit leaves it alone.
    float mtx[16];  // the camera matrix (rows = axes, translation +0x30)
    // VR: body_preview=orbit keeps the orbit while the body is posed from the trackers.
    if (fp_view) {
        self->cam.obstruction = 0;
        // As the engine's in-car view: a first-person view never blends in
        // from the previous camera (docs/reverse_engineering/camera_classes.md#camera-switch-blend).
        self->cam.switch_blend_time = 0.0f;
        self->cam.settings.lens.near_z = first_person::kNearPlane;  // the own body must not be clipped
        first_person::on_view_camera(self);  // CamSlot_ComposeSettings: this near wins over the slot's layer
        first_person_view(self, dt, in, mtx);
        head_hide::on_first_person_view(self->cam.target_handle);  // VR: the own head not drawn
    } else {
        orbit_view(self, dt, in, mtx);
        full_body::on_view(in.pose, mtx, false);  // VR: the facing base for the orbit preview
    }

    if (self->stick_used == 0) {
        const float sy = self->look_stick[1];
        const float sx = self->look_stick[0];
        if (sy * sy > kStickThreshold || sx * sx > kStickThreshold) {
            self->stick_used = 1;
        }
    }

    // The working pose (Pose_Copy: the serial becomes max(old, 1) + 1).
    Pose working;
    working.pos[0] = mtx[12];
    working.pos[1] = mtx[13];
    working.pos[2] = mtx[14];
    working.serial = 1;
    FUN_00823400(mtx, working.quat);
    std::memcpy(self->cam.working.pos, working.pos, sizeof(working.pos));
    std::memcpy(self->cam.working.quat, working.quat, sizeof(working.quat));
    const uint32_t serial = self->cam.working.serial;
    self->cam.working.serial = (serial > working.serial ? serial : working.serial) + 1;

    const float scale = self->aim_mode ? kQuarter : kOne;
    self->cam.lens_scale_out[0] = self->blend_block[10] * scale;
    self->cam.lens_scale_out[1] = self->blend_block[11] * scale;
    Cam_Update(&self->cam, dt);

    self->aim_mode_prev = self->aim_mode;
    self->aim_flag = 0;
    self->flag99c = 0;
    self->last_af30 = in.af30;
}

} // namespace mc2vr::reimpl
