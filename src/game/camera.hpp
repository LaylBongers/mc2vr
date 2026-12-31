// Gameplay cameras and the pose store (docs/reverse_engineering/camera_classes.md,
// docs/reverse_engineering/character_pose.md): typed data and the original
// functions the carrier calls.
#pragma once

#include <cstddef>
#include <cstdint>

#include "game/function.hpp"

namespace mc2vr::game {

// A pose as the pose store hands it out (and the camera objects keep it):
// position, a change serial, rotation quaternion. Pose_Copy semantics: the
// serial becomes max(source, destination) + 1.
struct Pose {
    float pos[3];
    uint32_t serial;
    float quat[4];  // x, y, z, w
};
static_assert(sizeof(Pose) == 0x20);

// The pose of the object behind a handle (EDI) into out (ESI); AL = found.
// 427 call sites; reads only (the record's serial is not bumped).
inline constexpr Function<bool(uint32_t handle, Pose *out)> PoseStore_GetPoseByHandle{
    "PoseStore_GetPoseByHandle", 0x00665a60u, {EDI, ESI}};

// A camera's lens settings (the settings record's +0x40..+0x67).
struct CamLens {
    float near_z;   // m
    float far_z;    // m
    float fov;      // radians (4:3-normalized)
    float dof[5];   // near start/end, far start/end, strength
    float x60, x64;
};
static_assert(sizeof(CamLens) == 0x28);

// A camera settings record (0x68 bytes): a 4x4 matrix and the lens.
struct CamSettings {
    float matrix[16];
    CamLens lens;  // +0x40
};
static_assert(sizeof(CamSettings) == 0x68);

// The base camera (Cam_*): the fields the carrier uses; layout in Ghidra
// (plates on CamHuman_Update, Cam_Update, Camera_GetSettings).
struct Cam {
    uint8_t x000[0x20];
    uint32_t target_handle;   // +0x20: the character it follows (pose store / PhysicsActor key)
    Pose working;             // +0x24: the working pose (Cam_Update makes it the output)
    uint8_t x044[0x414 - 0x44];
    float lens_scale_out[2];  // +0x414: read by Cam_Update (CamHuman: its blend block's last pair, x0.25 in aim mode)
    uint8_t x41c[0x4fc - 0x41c];
    uint8_t obstruction;      // +0x4fc: Cam_Update runs vtable slot 15 (pull-in + near-plane clearance)
    uint8_t x4fd[0x514 - 0x4fd];
    // The switch blend (Cam_BeginSwitchBlend / Cam_UpdateSwitchBlend,
    // docs/reverse_engineering/camera_classes.md#camera-switch-blend): while
    // > 0, Cam_Update eases the output pose in from the previous camera's.
    // A first-person view zeroes it before Cam_Update (CamCar_Update's in-car view).
    float switch_blend_time;  // +0x514
    uint8_t x518[0x5a0 - 0x518];
    CamSettings settings;     // +0x5a0: Camera_GetSettings copies it to the camera table (near at +0x5e0)
    uint8_t x608[0x610 - 0x608];
};
static_assert(offsetof(Cam, target_handle) == 0x20 && offsetof(Cam, working) == 0x24 &&
              offsetof(Cam, lens_scale_out) == 0x414 && offsetof(Cam, obstruction) == 0x4fc &&
              offsetof(Cam, switch_blend_time) == 0x514 &&
              offsetof(Cam, settings) == 0x5a0 && offsetof(Cam, settings.lens.near_z) == 0x5e0 &&
              sizeof(Cam) == 0x610);

// The height smoother at CamHuman +0x7c4 (FUN_0070d5c0).
struct CamSmoother {
    float state[3];  // reset by the camera before each step
    float x0c;
    float value;     // +0x10: the result
    uint8_t x14[4];
};
static_assert(sizeof(CamSmoother) == 0x18);

// The on-foot camera (class type name "human", vtable CamHuman_vtbl); roles
// as far as CamHuman_Update shows them (reimpl/camera/cam_human_update.hpp).
struct CamHuman {
    Cam cam;                  // the base camera (+0x000..+0x60f)
    float look_stick[2];      // +0x610: look stick x, y
    float yaw;                // +0x618: orbit yaw, radians, wrapped to [-pi, pi)
    float pitch;              // +0x61c: normalized pitch [0, 1], 0.5 at rest
    uint8_t x620[0x700 - 0x620];
    float offset_smooth[3];   // +0x700: an offset added to the camera position, decaying to 0
    uint8_t x70c[0x718 - 0x70c];
    float pivot_curve[3][3];  // +0x718: pivot Bezier over pitch (a, b, c)
    float look_curve[3][3];   // +0x73c: look-at Bezier over pitch (a, b, c)
    uint8_t x760[0x7b0 - 0x760];
    float actor_mode_time;    // +0x7b0: time in the actor's +0x2f4 mode (0 outside it)
    float actor_timer;        // +0x7b4
    uint8_t x7b8[0x7c4 - 0x7b8];
    CamSmoother height;       // +0x7c4: the camera height smoother
    uint8_t aim_flag;         // +0x7dc: cleared every update
    uint8_t aim_mode;         // +0x7dd: aim (crouch-zoom) mode
    uint8_t aim_mode_prev;    // +0x7de: last update's aim_mode
    uint8_t x7df;
    float last_af30;          // +0x7e0: FUN_0071af30's result
    uint8_t x7e4[0x964 - 0x7e4];
    uint8_t stick_used;       // +0x964: set once the look stick moved past 0.1^2
    uint8_t x965[0x990 - 0x965];
    float mode_time;          // +0x990: time since aim mode turned on
    uint8_t x994[0x99c - 0x994];
    uint8_t flag99c;          // +0x99c: cleared every update
    uint8_t x99d[0x9d8 - 0x99d];
    float blend_block[12];    // +0x9d8: FUN_0071c1d0's block, smoothed (FUN_0071c360); [10..11] -> lens_scale_out
};
static_assert(offsetof(CamHuman, look_stick) == 0x610 && offsetof(CamHuman, yaw) == 0x618 &&
              offsetof(CamHuman, pitch) == 0x61c && offsetof(CamHuman, offset_smooth) == 0x700 &&
              offsetof(CamHuman, pivot_curve) == 0x718 && offsetof(CamHuman, look_curve) == 0x73c &&
              offsetof(CamHuman, actor_mode_time) == 0x7b0 && offsetof(CamHuman, actor_timer) == 0x7b4 &&
              offsetof(CamHuman, height) == 0x7c4 && offsetof(CamHuman, aim_flag) == 0x7dc &&
              offsetof(CamHuman, aim_mode) == 0x7dd && offsetof(CamHuman, aim_mode_prev) == 0x7de &&
              offsetof(CamHuman, last_af30) == 0x7e0 && offsetof(CamHuman, stick_used) == 0x964 &&
              offsetof(CamHuman, mode_time) == 0x990 && offsetof(CamHuman, flag99c) == 0x99c &&
              offsetof(CamHuman, blend_block) == 0x9d8);
inline constexpr uintptr_t kCamHumanVtbl = 0x00bd20b8u;

// The physics actor component: the fields CamHuman_Update reads.
struct PhysicsActor {
    uint8_t x000[0x170];
    uint32_t state;        // +0x170 (1, 4 seen)
    uint8_t x174[0x2f4 - 0x174];
    uint8_t aim_mode;      // +0x2f4
    uint8_t x2f5[0x2fc - 0x2f5];
    float aim_target[3];   // +0x2fc
    float aim_from[3];     // +0x308
};
static_assert(offsetof(PhysicsActor, state) == 0x170 && offsetof(PhysicsActor, aim_mode) == 0x2f4 &&
              offsetof(PhysicsActor, aim_target) == 0x2fc && offsetof(PhysicsActor, aim_from) == 0x308);

// The physics actor component store (g_CompType_PhysicsActor; ComponentStore_Find
// returns the record, whose first dword is the component).
inline constexpr uintptr_t g_CompType_PhysicsActor = 0x017be888u;
inline constexpr Function<PhysicsActor **(void *store, uint32_t handle)> ComponentStore_Find{
    "ComponentStore_Find", 0x00587d80u, {ECX, EAX}};
// Physics actor vtable +0xe0: the actor kind (1 = the on-foot human, 4 seen).
inline constexpr Method<int(PhysicsActor *actor)> PhysicsActor_GetKind{"PhysicsActor_GetKind", 0xe0, {ECX}};

// float math helpers. Their x87 results are unrounded (long double): callers
// keep computing on the x87 stack.
inline constexpr Function<long double(float x)> Float_Sqrt{"Float_Sqrt", 0x00401740u, {STK}, RET_ST0};
inline constexpr Function<long double(float x)> Float_Floor{"Float_Floor", 0x004078f0u, {STK}, RET_ST0};
// wrap(cur + wrap(target - cur) * t), wrap to [-pi, pi).
inline constexpr Function<float(float target, float cur, float t)> Angle_LerpWrapped{
    "Angle_LerpWrapped", 0x00822f10u, {XMM0, STK, STK}, RET_ST0};

// The static D3DX (stdcall).
inline constexpr Function<float *(float *out, const float *q)> D3DXQuaternionNormalize{
    "D3DXQuaternionNormalize", 0x0096bd7cu, {STK, STK}};
inline constexpr Function<float *(float *out, const float *q)> D3DXMatrixRotationQuaternion{
    "D3DXMatrixRotationQuaternion", 0x0096bd82u, {STK, STK}};
inline constexpr Function<float *(float *out, float angle)> D3DXMatrixRotationX{
    "D3DXMatrixRotationX", 0x0096bd88u, {STK, STK}};
inline constexpr Function<float *(float *out, float angle)> D3DXMatrixRotationY{
    "D3DXMatrixRotationY", 0x0096bd8eu, {STK, STK}};
inline constexpr Function<float *(float *out, const float *v, const float *m)> D3DXVec3TransformNormal{
    "D3DXVec3TransformNormal", 0x0096bd76u, {STK, STK, STK}};

// CamHuman_Update (CamHuman_vtbl slot 4): thiscall(camera, dt), ret 4.
// Reimplemented: reimpl/camera/cam_human_update.hpp.
inline constexpr Function<void(CamHuman *self, float dt)> CamHuman_Update{
    "CamHuman_Update", 0x0071dd80u, {ECX, STK}, Pops{4}};
// Its callees (all plaintext; conventions from their disassembly).
// The camera's lock target (a pose handle; 0 = none), also kept at +0x98c:
// 0 while the player rides; else the player's aim target +0x11c (validated by
// FUN_0070d3b0), else the previous lock while it stays within an angle window.
inline constexpr Function<uint32_t(CamHuman *self, const Pose *pose)> CamHuman_FindLockTarget{
    "CamHuman_FindLockTarget", 0x0071c7b0u, {STK, STK}};
// Writes the 12-float block for the actor state into out; returns out.
inline constexpr Function<float *(CamHuman *self, float *out, uint32_t kind4)> FUN_0071c1d0{
    "FUN_0071c1d0", 0x0071c1d0u, {EDI, ESI, STK}};
// out[i] = smooth(current[i] -> target[i], 0.5, dt) for 12 floats; returns out.
inline constexpr Function<float *(const float *target, const float *current, float *out, float dt)> FUN_0071c360{
    "FUN_0071c360", 0x0071c360u, {ECX, EDX, STK, STK}};
inline constexpr Function<uint32_t(CamHuman *self)> FUN_0071bf70{"FUN_0071bf70", 0x0071bf70u, {STK}};
inline constexpr Function<float(CamHuman *self, float dt)> FUN_0071af30{
    "FUN_0071af30", 0x0071af30u, {STK, STK}, RET_XMM0};
inline constexpr Function<void(CamHuman *self, float dt, uint32_t lock_target, const Pose *pose, float *yaw_delta,
                               float *pitch_delta)>
    CamHuman_ComputeLookDeltas{"CamHuman_ComputeLookDeltas", 0x0071d8d0u, {STK, STK, STK, STK, STK, STK}};
inline constexpr Function<void(CamHuman *self, uint32_t lock_target, const float *block, const Pose *pose, float af30)>
    FUN_0071d1e0{"FUN_0071d1e0", 0x0071d1e0u, {ESI, STK, STK, STK, STK}};
inline constexpr Function<float(float x, float a, float b, float dt)> FUN_0071bc30{
    "FUN_0071bc30", 0x0071bc30u, {XMM0, STK, STK, STK}, RET_XMM0};
// Quadratic Bezier (a, b, c) at t (clamped to the ends) into out; cdecl.
inline constexpr Function<void(float t, const float *a, const float *b, const float *c, float *out)> FUN_0070cda0{
    "FUN_0070cda0", 0x0070cda0u, {XMM0, EDX, ESI, ECX, STK}};
// The smoother at ESI toward target over dt; result at +0x10.
inline constexpr Function<void(CamSmoother *smoother, float target, float dt)> FUN_0070d5c0{
    "FUN_0070d5c0", 0x0070d5c0u, {ESI, STK, STK}};
// Aim-mode sway on the camera matrix (rows = axes, translation +0x30).
inline constexpr Function<void(CamHuman *self, PhysicsActor *actor, float *matrix)> CamHuman_ApplyAimSway{
    "CamHuman_ApplyAimSway", 0x0071e710u, {EAX, EDI, ESI}};
// Rotation of a 4x4 matrix (ESI) as a quaternion into out.
inline constexpr Function<void(const float *matrix, float *quat)> FUN_00823400{
    "FUN_00823400", 0x00823400u, {ESI, STK}};
inline constexpr Function<void(Cam *self, float dt)> Cam_Update{"Cam_Update", 0x0070fe60u, {ECX, STK}};

// The camera's shake state (cam+0x80; layout on the CamShake_ApplyToPose
// plate): the timed shake list, impulse accumulators and springs that
// Cam_HandleEvent's shake events feed.
struct CamShake;
// Steps the shake state over dt (expires list entries, settles the springs,
// advances the global LCG) and applies it to pose: a rotation and offset
// (clamped), serial bumped. Its only caller is Cam_Update, last, on the output
// pose (cam+0x44). EAX = shake, ret 8.
inline constexpr Function<void(CamShake *shake, float dt, Pose *pose)> CamShake_ApplyToPose{
    "CamShake_ApplyToPose", 0x0070c350u, {EAX, STK, STK}, Pops{8}};
// Cam_Update's call of it (`call rel32`).
inline constexpr uintptr_t kCamUpdate_CallApplyShake = 0x0070fef6u;

// out = parent o local (position parent.pos + R(parent) * local.pos, rotation
// parent * local); cdecl(out, parent), EDI = local, returns out. The out
// serial is not written.
inline constexpr Function<Pose *(Pose *out, const Pose *parent, const Pose *local)> Pose_Compose{
    "Pose_Compose", 0x00825270u, {STK, STK, EDI}};
// The static zero/identity template the camera code copies into its matrices
// (Matrix_Copy3x4 source; the camera-table builder's pose clear block).
inline constexpr uintptr_t g_CameraPoseClearBlock = 0x00dfbbd0u;

// ---- the car camera (class "car", CamCar_vtbl; docs/reverse_engineering/camera_classes.md#camcar)
// Fields CamCar_Update and its in-car view use; full map on the CamCar_Ctor plate.
struct CamCar {
    Cam cam;                       // +0x000 (target_handle = the vehicle)
    uint8_t x610[0x618 - 0x610];
    uint8_t view_toggle;           // +0x618: request (event 0xa4df446d, VehicleSeat_UpdateWeapon); CamCar_Reset clears it
    uint8_t x619[3];
    int32_t view_mode;             // +0x61c: 0 orbit, 1 in-car view
    uint8_t x620[0x690 - 0x620];
    float fp_offset[3];            // +0x690: CameraCarPreset FirstPersonOffset (vehicle frame)
    float fp_pitch;                // +0x69c: FirstPersonPitch
    float fp_reverse_offset[3];    // +0x6a0: FirstPersonReverseOffset
    float fp_reverse_pitch;        // +0x6ac: FirstPersonReversePitch
    uint8_t x6b0[0x6bc - 0x6b0];
    uint32_t character;            // +0x6bc: the rider (the event filter)
    uint8_t x6c0[0x6c8 - 0x6c0];
    uint8_t look_back;             // +0x6c8: momentary (event 0xaa535a9f, R3 held); the in-car view clears it
    uint8_t x6c9[0x6d0 - 0x6c9];
};
static_assert(offsetof(CamCar, view_toggle) == 0x618 && offsetof(CamCar, view_mode) == 0x61c &&
              offsetof(CamCar, fp_offset) == 0x690 && offsetof(CamCar, fp_pitch) == 0x69c &&
              offsetof(CamCar, fp_reverse_offset) == 0x6a0 && offsetof(CamCar, fp_reverse_pitch) == 0x6ac &&
              offsetof(CamCar, character) == 0x6bc && offsetof(CamCar, look_back) == 0x6c8 &&
              sizeof(CamCar) == 0x6d0);
inline constexpr uintptr_t kCamCarVtbl = 0x00bd2018u;
inline constexpr uintptr_t kCamScriptVtbl = 0x00bd2110u;  // class "script" (cinematic / hijack QTE shots)
inline constexpr uintptr_t kCamPdaVtbl = 0x00bce478u;     // class "pda" (satellite designator overhead camera)

// Activation snapshot passed to Cam::OnActivate (vtable +0x08), populated from
// the outgoing camera by CamActivateInfo_FromCamera (FUN_0070a5c0).
struct CamActivateInfo {
    uint32_t class_id;  // +0x00: old_cam->vtable[+0x2c]()
    Pose pose;          // +0x04..+0x23: CameraEntity_GetPoseRecord(old_cam)
    float vel[3];       // +0x24..+0x2f: old_cam +0x70..+0x78
};
static_assert(sizeof(CamActivateInfo) == 0x30);

// Populates CamActivateInfo (ESI) from old_cam (EDI); returns out.
inline constexpr Function<CamActivateInfo *(Cam *old_cam, CamActivateInfo *out)> CamActivateInfo_FromCamera{
    "CamActivateInfo_FromCamera", 0x0070a5c0u, {EDI, ESI}};
// Cam vtable +0x08 (OnActivate): thiscall(cam, prev_info_or_null), ret 4.
// For CamPda (0x0071f330), copies yaw from prev_info->pose.quat and initializes
// the overhead working pose.
inline constexpr Method<void(Cam *self, const CamActivateInfo *prev)> Cam_OnActivate{
    "Cam_OnActivate", 0x08, {ECX, STK}};

// CamCar_Update (CamCar_vtbl slot 4): thiscall(camera, dt), ret 4.
// Reimplemented: reimpl/camera/cam_car_update.hpp.
inline constexpr Function<void(CamCar *self, float dt)> CamCar_Update{
    "CamCar_Update", 0x00717ba0u, {ECX, STK}, Pops{4}};
// Re-seeds the orbit from the vehicle, clears the toggle, the inputs and the
// look-back flags: stdcall(camera), ret 4.
inline constexpr Function<void(CamCar *self)> CamCar_Reset{"CamCar_Reset", 0x00716010u, {STK}, Pops{4}};
// The orbit view into the working pose: stdcall(camera, dt), ret 8.
inline constexpr Function<void(CamCar *self, float dt)> CamCar_UpdateOrbitView{
    "CamCar_UpdateOrbitView", 0x00716f50u, {STK, STK}, Pops{8}};

// ---- the camera-table slot's lens settings (near, far, fov, DOF) ----------------------
// A slot (g_CameraTable, stride 0x620) composes its entry's settings record
// through three blend layers (FUN_0070b200 each): +0x1f0 (DOF, output +0x31c..),
// +0x350 (fov, output +0x478), +0x4b0 (near/far, output +0x5d0/+0x5d4). A layer
// eases from a start snapshot toward a target record over a duration; with
// its byte +0x158 set it blends toward its own stored record (+0xe0) instead
// of the live camera's.
// One blend layer (CamSlotLayer_Blend): three settings records 0x70 apart.
struct CamSlotLayer {
    CamSettings stored;   // +0x00: the target while `frozen`
    uint8_t x068[8];
    CamSettings start;    // +0x70: the snapshot it eases from
    uint8_t x0d8[8];
    CamSettings out;      // +0xe0: the result (lens at +0x120)
    uint8_t x148[8];
    float time;           // +0x150
    float duration;       // +0x154
    uint8_t frozen;       // +0x158: blend toward `stored`, not the live camera
    uint8_t x159[7];
};
static_assert(sizeof(CamSlotLayer) == 0x160 && offsetof(CamSlotLayer, out.lens) == 0x120 &&
              offsetof(CamSlotLayer, frozen) == 0x158);

// A g_CameraTable slot (stride 0x620): the fields the carrier uses.
struct CamSlot {
    uint8_t x000[0x1e0];
    Cam *camera;              // +0x1e0
    uint8_t x1e4[0x1f0 - 0x1e4];
    CamSlotLayer dof_layer;   // +0x1f0: its out.lens.dof is the entry's DOF
    CamSlotLayer fov_layer;   // +0x350: its out.lens.fov (+ fov_add) is the entry's fov
    CamSlotLayer lens_layer;  // +0x4b0: its out.lens near/far are the entry's
    uint8_t x610[0x618 - 0x610];
    float fov_add;            // +0x618
};
static_assert(offsetof(CamSlot, camera) == 0x1e0 && offsetof(CamSlot, dof_layer.out.lens.dof) == 0x31c &&
              offsetof(CamSlot, fov_layer.out.lens.fov) == 0x478 &&
              offsetof(CamSlot, lens_layer.out.lens.near_z) == 0x5d0 &&
              offsetof(CamSlot, lens_layer.out.lens.far_z) == 0x5d4 && offsetof(CamSlot, fov_add) == 0x618);

// The camera's settings into the record at ESI; returns it. stdcall(camera).
inline constexpr Function<CamSettings *(CamSettings *record, Cam *camera)> Camera_GetSettings{
    "Camera_GetSettings", 0x007141d0u, {ESI, STK}};
// Record copy (EDI -> ESI).
inline constexpr Function<void(const CamSettings *src, CamSettings *dst)> CamRecord_Copy{
    "CamRecord_Copy", 0x005eff20u, {EDI, ESI}};
// One blend layer (ECX) toward the record (EDX) over dt (XMM0).
inline constexpr Function<void(CamSlotLayer *layer, const CamSettings *record, float dt)> CamSlotLayer_Blend{
    "CamSlotLayer_Blend", 0x0070b200u, {ECX, EDX, XMM0}};
// The record's settings (ECX) into the slot's active entry (EAX).
inline constexpr Function<void(const CamSettings *record, CamSlot *slot)> CamSlot_WriteEntrySettings{
    "CamSlot_WriteEntrySettings", 0x00466640u, {ECX, EAX}};
// Assigns camera (or null) to a g_CameraTable slot: stdcall(slot, camera,
// player), ret 0xc. Deactivates old camera (vtbl +0xc), installs new camera at
// slot+0x1e0, starts switch blend, and calls new camera's OnActivate (vtbl +0x8).
inline constexpr Function<void(CamSlot *slot, Cam *camera, uint8_t *player)> CamSlot_SetCamera{
    "CamSlot_SetCamera", 0x0070abc0u, {STK, STK, STK}, Pops{0xc}};

// The slot's entry settings from its camera through the layers: stdcall(slot,
// dt), ret 8; CameraTable_FillFromPose's last step. Reimplemented:
// reimpl/camera/slot_settings.hpp.
inline constexpr Function<void(CamSlot *slot, float dt)> CamSlot_ComposeSettings{
    "CamSlot_ComposeSettings", 0x0070af10u, {STK, STK}, Pops{8}};

}  // namespace mc2vr::game
