// Gameplay cameras and the pose store (docs/reverse_engineering/camera_classes.md,
// docs/reverse_engineering/character_pose.md): typed data and the original
// functions the carrier calls.
#pragma once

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

// The on-foot camera (class type name "human", vtable CamHuman_vtbl). Fields
// the carrier touches; layout in Ghidra (plates on CamHuman_Update, Cam_Update).
// Roles are as far as CamHuman_Update shows them (reimpl/camera/cam_human_update.hpp).
namespace cam_human {
inline constexpr uintptr_t kVtbl = 0x00bd20b8u;
inline constexpr uintptr_t kTargetHandle = 0x20;  // u32: the character it follows (pose store / PhysicsActor key)
inline constexpr uintptr_t kWorkingPos = 0x24;    // float[3]; +0x30 serial, +0x34 quat
inline constexpr uintptr_t kWorkingSerial = 0x30; // u32
inline constexpr uintptr_t kWorkingQuat = 0x34;   // float[4]
inline constexpr uintptr_t kPairOut = 0x414;      // float[2]: kPair times 0.25 (aim mode) or 1, read by Cam_Update
inline constexpr uintptr_t kObstruction = 0x4fc;  // u8: Cam_Update runs slot 15 (pull-in + near-plane clearance)
inline constexpr uintptr_t kNear = 0x5e0;         // float: near plane, m (base camera settings block +0x5a0; default 0.2;
                                                  // FUN_007141d0 copies it to the camera-table entry +0x50)
inline constexpr uintptr_t kLookStick = 0x610;    // float[2]: look stick x, y
inline constexpr uintptr_t kYaw = 0x618;          // float: orbit yaw, radians, wrapped to [-pi, pi)
inline constexpr uintptr_t kPitch = 0x61c;        // float: normalized pitch [0, 1], 0.5 at rest
inline constexpr uintptr_t kOffsetSmooth = 0x700; // float[3]: an offset added to the camera position, decaying to 0
inline constexpr uintptr_t kPivotCurve = 0x718;   // float[3][3]: pivot Bezier over pitch (a, b, c)
inline constexpr uintptr_t kLookCurve = 0x73c;    // float[3][3]: look-at Bezier over pitch (a, b, c)
inline constexpr uintptr_t kActorModeTime = 0x7b0; // float: time in the actor's +0x2f4 mode (0 outside it)
inline constexpr uintptr_t kActorTimer = 0x7b4;   // float
inline constexpr uintptr_t kHeightSmooth = 0x7c4; // the camera height smoother (FUN_0070d5c0); result at +0x10 (0x7d4)
inline constexpr uintptr_t kAimFlag = 0x7dc;      // u8, cleared every update
inline constexpr uintptr_t kAimMode = 0x7dd;      // u8: aim (crouch-zoom) mode; +0x7de = last update's value
inline constexpr uintptr_t kAimModePrev = 0x7de;  // u8
inline constexpr uintptr_t kLastAf30 = 0x7e0;     // float: FUN_0071af30's result
inline constexpr uintptr_t kStickUsed = 0x964;    // u8: set once the look stick moved past 0.1^2
inline constexpr uintptr_t kModeTime = 0x990;     // float: time since aim mode turned on
inline constexpr uintptr_t kFlag99c = 0x99c;      // u8, cleared every update
inline constexpr uintptr_t kOffsetBlend = 0x9d8;  // float[12]: smoothed FUN_0071c1d0 block (FUN_0071c360)
inline constexpr uintptr_t kPair = 0xa00;         // float[2]
}  // namespace cam_human

// The physics actor component store (g_CompType_PhysicsActor; ComponentStore_Find
// returns the record, whose first dword is the component).
inline constexpr uintptr_t g_CompType_PhysicsActor = 0x017be888u;
inline constexpr Function<uint8_t **(void *store, uint32_t handle)> ComponentStore_Find{
    "ComponentStore_Find", 0x00587d80u, {ECX, EAX}};
// Physics actor vtable +0xe0: the actor kind (1 = the on-foot human, 4 seen).
inline constexpr Method<int(uint8_t *actor)> PhysicsActor_GetKind{"PhysicsActor_GetKind", 0xe0, {ECX}};
// Physics actor fields CamHuman_Update reads.
namespace physics_actor {
inline constexpr uintptr_t kAimTarget = 0x2fc;  // float[3]
inline constexpr uintptr_t kAimFrom = 0x308;    // float[3]
inline constexpr uintptr_t kAimMode = 0x2f4;    // u8
inline constexpr uintptr_t kState = 0x170;      // u32 (1, 4 seen)
}  // namespace physics_actor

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
inline constexpr Function<void(uint8_t *self, float dt)> CamHuman_Update{
    "CamHuman_Update", 0x0071dd80u, {ECX, STK}, Pops{4}};
// Its callees (all plaintext; conventions from their disassembly).
inline constexpr Function<uint32_t(uint8_t *self, const Pose *pose)> FUN_0071c7b0{
    "FUN_0071c7b0", 0x0071c7b0u, {STK, STK}};
// Writes the 12-float block for the actor state into out; returns out.
inline constexpr Function<float *(uint8_t *self, float *out, uint32_t kind4)> FUN_0071c1d0{
    "FUN_0071c1d0", 0x0071c1d0u, {EDI, ESI, STK}};
// out[i] = smooth(current[i] -> target[i], 0.5, dt) for 12 floats; returns out.
inline constexpr Function<float *(const float *target, const float *current, float *out, float dt)> FUN_0071c360{
    "FUN_0071c360", 0x0071c360u, {ECX, EDX, STK, STK}};
inline constexpr Function<uint32_t(uint8_t *self)> FUN_0071bf70{"FUN_0071bf70", 0x0071bf70u, {STK}};
inline constexpr Function<float(uint8_t *self, float dt)> FUN_0071af30{
    "FUN_0071af30", 0x0071af30u, {STK, STK}, RET_XMM0};
inline constexpr Function<void(uint8_t *self, float dt, uint32_t c7b0, const Pose *pose, float *yaw_delta,
                               float *pitch_delta)>
    CamHuman_ComputeLookDeltas{"CamHuman_ComputeLookDeltas", 0x0071d8d0u, {STK, STK, STK, STK, STK, STK}};
inline constexpr Function<void(uint8_t *self, uint32_t c7b0, const float *block, const Pose *pose, float af30)>
    FUN_0071d1e0{"FUN_0071d1e0", 0x0071d1e0u, {ESI, STK, STK, STK, STK}};
inline constexpr Function<float(float x, float a, float b, float dt)> FUN_0071bc30{
    "FUN_0071bc30", 0x0071bc30u, {XMM0, STK, STK, STK}, RET_XMM0};
// Quadratic Bezier (a, b, c) at t (clamped to the ends) into out; cdecl.
inline constexpr Function<void(float t, const float *a, const float *b, const float *c, float *out)> FUN_0070cda0{
    "FUN_0070cda0", 0x0070cda0u, {XMM0, EDX, ESI, ECX, STK}};
// The smoother at ESI toward target over dt; result at +0x10.
inline constexpr Function<void(uint8_t *smoother, float target, float dt)> FUN_0070d5c0{
    "FUN_0070d5c0", 0x0070d5c0u, {ESI, STK, STK}};
// Aim-mode sway on the camera matrix (rows = axes, translation +0x30).
inline constexpr Function<void(uint8_t *self, uint8_t *actor, float *matrix)> CamHuman_ApplyAimSway{
    "CamHuman_ApplyAimSway", 0x0071e710u, {EAX, EDI, ESI}};
// Rotation of a 4x4 matrix (ESI) as a quaternion into out.
inline constexpr Function<void(const float *matrix, float *quat)> FUN_00823400{
    "FUN_00823400", 0x00823400u, {ESI, STK}};
inline constexpr Function<void(uint8_t *self, float dt)> Cam_Update{"Cam_Update", 0x0070fe60u, {ECX, STK}};

}  // namespace mc2vr::game
