// The player object (docs/reverse_engineering/player_input.md): the fields the
// carrier uses and the lookup.
#pragma once

#include <cstdint>

#include "game/function.hpp"
#include "game/global.hpp"

namespace mc2vr::game {

// The player object with index i (0, 1; its +0x2c), or null. cdecl.
inline constexpr Function<uint8_t *(int index)> Player_GetByIndex{"Player_GetByIndex", 0x006cdc90u, {STK}};

namespace player {
inline constexpr uintptr_t kScriptHandle = 0x1c; // u32: passed to the context-action script messages
inline constexpr uintptr_t kHuman = 0x20;        // u32 character handle
inline constexpr uintptr_t kBinding = 0x38;      // InputBinding (game/input.hpp): what the modes query
inline constexpr uintptr_t kPadState = 0x40;     // PadState* (the binding at +0x38: +8 = pad)
inline constexpr uintptr_t kActionId = 0x88;     // i32 context action (2 PickupWeapon, 3 TakeAmmo)
inline constexpr uintptr_t kActionTarget = 0x8c; // u32 handle
inline constexpr uintptr_t kActionText16 = 0x94; // char[]: action 16's text
inline constexpr uintptr_t kGrappleArmed = 0x158;// u8: 0 = grapple prompts get the [neut] prefix
inline constexpr uintptr_t kNearbyCount = 0x468; // i32: nearby pickup candidates
inline constexpr uintptr_t kNearby = 0x46c;      // u32[]: their handles
inline constexpr uintptr_t kModes = 0x04;       // PlayerMode*: the mode list, highest list priority first (docs/reverse_engineering/player_modes.md)
inline constexpr uintptr_t kViewCamera = 0x08;  // Cam*: active view/camera owner selected by Player_SelectViewMode
inline constexpr uintptr_t kModeBitsLo = 0x10;  // u32: merged mode bitmask low dword (+0x14 high), written by Player_SelectViewMode
inline constexpr uintptr_t kModeBitsHi = 0x14;
inline constexpr uintptr_t kBindingMask = 0x48;  // u32: the binding's (+0x38) enable mask, low dword (+0x4c the high one)
inline constexpr uintptr_t kInputEnabled = 0x244;// u8: LuaPlayer_SetInputEnabled; 0 = no mode sees any low-dword id
inline constexpr uintptr_t kInPmc = 0x463;       // u8: LuaPlayer_SetInPmc; the on-foot controls drop the combat ids (kPmcKeep)
inline constexpr uintptr_t kPdaMenuMode = 0x1a4; // PlayerModePdaMenu* while dialog/support menu mode is pushed, else 0
inline constexpr uintptr_t kPdaMode = 0x1a8;     // PlayerModePda* while satellite map mode (Player_SetPdaMapMode) is active, else 0
inline constexpr uintptr_t kCinematicMode = 0x1b4;// PlayerModeScript* while in cinematic mode (Player_SetCinematicMode), else 0
// The aim ray (Player_UpdateAimRay; docs/reverse_engineering/player_input.md#aim-ray).
inline constexpr uintptr_t kViewIndex = 0x2c;    // i32: own camera-table slot - 3 (while +0x58 is set)
inline constexpr uintptr_t kPadIndex = 0x30;     // i32: -1 = none
inline constexpr uintptr_t kNoSticky = 0x24;     // u32: nonzero = no sticky target
inline constexpr uintptr_t kOwnView = 0x58;      // u8: the player has its own camera slot (+0x2c + 3)
inline constexpr uintptr_t kReticleOffsetX = 0x114;// float: the reticle's horizontal offset
inline constexpr uintptr_t kReticleOffset = 0x118;// float: the reticle's vertical offset (the ray goes through it)
inline constexpr uintptr_t kAimTarget = 0x11c;   // u32: the current aim target (cone scan, else the ray's hit)
inline constexpr uintptr_t kAimHuman = 0x120;    // u32: the human the ray's last hit belongs to
inline constexpr uintptr_t kAimPoint = 0x124;    // vec3: last frame's ray hit, else 200 m out
inline constexpr uintptr_t kAimOrigin = 0x130;   // vec3
inline constexpr uintptr_t kAimDir = 0x13c;      // vec3, normalized
inline constexpr uintptr_t kReticleAngle = 0x154;// float: atan2(reticle offset, near)
inline constexpr uintptr_t kStickyTarget = 0x15c;// u32: the grapple / hijack candidate
inline constexpr uintptr_t kStickyTime = 0x160;  // float: s left
inline constexpr uintptr_t kAimQuery = 0x174;    // u32: the async raycast in flight, 0 = none
inline constexpr uintptr_t kAimLock = 0x1b0;     // object*: +0x10 on, +0xb8 target -> the ray's point (PlayerAimLock_GetPoint)
inline constexpr uintptr_t kZoom = 0x4f0;        // float: the fov zoom factor
}  // namespace player

// ---- the player modes (docs/reverse_engineering/player_modes.md) -------------

// A PlayerMode: a vtable, the next mode in the player's list at +0x08. The
// vtables of the base modes (one per situation) and their own fields.
namespace player_mode {
inline constexpr uintptr_t kNext = 0x08;           // PlayerMode*
inline constexpr uintptr_t kOnFootVtbl = 0x00bce750u;
inline constexpr uintptr_t kVehicleEnterVtbl = 0x00bce7a8u;
inline constexpr uintptr_t kVehicleVtbl = 0x00bce800u;
// The overlays (above the base mode; list priority +0x38 in the note).
inline constexpr uintptr_t kPdaVtbl = 0x00bce648u;
inline constexpr uintptr_t kPdaLikeVtbl = 0x00bce540u;  // no static reference
inline constexpr uintptr_t kDebugVtbl = 0x00bce598u;
inline constexpr uintptr_t kPdaMenuVtbl = 0x00bce5f0u;
inline constexpr uintptr_t kBinocularsVtbl = 0x00bce6f8u;
inline constexpr uintptr_t kNullVtbl = 0x00bce858u;
inline constexpr uintptr_t kScriptVtbl = 0x00bce6a0u;   // cinematic mode (Player_SetCinematicMode)
inline constexpr uintptr_t kSubscription = 0x0c;   // PlayerModeVehicle's event subscription (not the vehicle: docs/reverse_engineering/player_modes.md)
inline constexpr uintptr_t kSeatController = 0x14; // ControllerPlayer*: PlayerModeVehicle's seat controller (VehicleSeatController_Create)
inline constexpr uintptr_t kPdaMenuDialogFlag = 0x18; // u8 on PlayerModePdaMenu: 1 = Lua_GuiSetDialogBoxMode (menus), 0 = Lua_GuiSetSupportMenuMode
inline constexpr uintptr_t kPdaCamera = 0x0c;         // Cam*: CamPda owned by PlayerModePda (created in OnEnter 0x006a8a70, deleted in OnExit 0x006a8c30)
inline constexpr uintptr_t kPdaCancelFlag = 0x49;     // u8 on PlayerModePda: read in PlayerModePda_Update (0x006a8e43); nonzero runs mode+0x40 cancel callback (SatelliteTargettingCancel) and clears it
// The ids PlayerModeOnFoot_UpdateControls keeps while player +0x463 (in the
// PMC): all but A, X, B, LT, LB, RT, RB, R3 (ANDed into the binding's mask
// for the controller's call, restored after).
inline constexpr uint32_t kPmcKeep = 0xff89fe3fu;
}  // namespace player_mode

// PlayerMode vtable +0x3c: the logical pad ids the mode claims (thiscall, a
// u64 in EDX:EAX; plain getters on every vtable, Pda's and Binoculars' read
// a field of the mode).
inline uint64_t PlayerMode_GetInputMask(const uint8_t *mode)
{
    using Fn = uint64_t(__attribute__((thiscall)) *)(const uint8_t *);
    const Fn fn = (*reinterpret_cast<Fn *const *>(mode))[0x3c / 4];
    return fn(mode);
}

// PlayerMode virtual methods used by Player_SelectViewMode (all thiscall).
struct Cam;
inline constexpr Method<int(uint8_t *mode)> PlayerMode_GetCameraPriority{"PlayerMode_GetCameraPriority", 0x20, {ECX}};
inline constexpr Method<Cam *(uint8_t *mode)> PlayerMode_GetCamera{"PlayerMode_GetCamera", 0x24, {ECX}};
inline constexpr Method<int(uint8_t *mode)> PlayerMode_GetMaskPriority{"PlayerMode_GetMaskPriority", 0x30, {ECX}};
inline constexpr Method<void(uint8_t *mode, uint64_t *vals, uint64_t *ignore_mask)> PlayerMode_GetMaskBits{
    "PlayerMode_GetMaskBits", 0x34, {ECX, STK, STK}};
inline constexpr Method<float *(uint8_t *mode, float *out_xy)> PlayerMode_GetReticleOffset{
    "PlayerMode_GetReticleOffset", 0x40, {ECX, STK}};
inline constexpr Method<int(uint8_t *mode)> PlayerMode_GetReticlePriority{"PlayerMode_GetReticlePriority", 0x44, {ECX}};

// Player_SelectViewMode (0x006a1c70..0x006a1e55): ESI = player, plain ret.
// Called by Player_ApplyModeChanges_Native (0x024f193f) after linking/unlinking
// modes and BEFORE destroying removed modes. Reimplemented:
// reimpl/player/select_view_mode.hpp.
inline constexpr Function<void(uint8_t *player)> Player_SelectViewMode{
    "Player_SelectViewMode", 0x006a1c70u, {ESI}};
// Copies camera +0x4f5 state from old_cam (EAX) to player->kViewCamera
// (stdcall(player), ret 4) when the view camera changes in Player_SelectViewMode.
inline constexpr Function<void(Cam *old_cam, uint8_t *player)> FUN_006a5330{
    "FUN_006a5330", 0x006a5330u, {EAX, STK}, Pops{4}};
// Default vertical reticle offset (0.25f) when no mode provides one.
using g_DefaultReticleOffsetY = Global<float, 0x00bbc7dcu>;

// Player_SetCinematicMode (thunk 0x006a2250, slot 0x024dcea0 lazily patched to
// the mutated .text body 0x006b41b0): EAX = player, stdcall(bEnable, b2, f, i),
// ret 0x10. Enable (when +0x1b4 is 0): a new PlayerModeScript (vtable
// 0x00bce6a0; +0x10 b2, +0x14 f, +0x18 i) stored at +0x1b4 and pushed on the
// player's mode stack (FUN_006a0510: its OnEnter PlayerModeScript_CreateCamera);
// disable pops it and clears +0x1b4. The only creator of the script mode.
// Called from LuaPlayer_SetCinematicMode (0x005dc039) and a network mirror of
// player 0's cinematic mode for another player (0x006baffa). Not called by
// the carrier: both call sites are MidHooked (hooks/weapons.cpp).

// Lua: reads the stack argument at index (1-based) as an object handle into
// *out (light userdata: the value; nil: 0). ESI = index, EDI = &L, stack =
// out, ret 4; 0 = no such argument or not a handle.
inline constexpr Function<int(int index, void *const *lua, uint32_t *out)> LuaArg_GetHandle{
    "LuaArg_GetHandle", 0x0059ff40u, {ESI, EDI, STK}, Pops{4}};

// Context actions (the Y prompt; docs/reverse_engineering/context_action.md).
// Ids 1 Grapple, 2 PickupWeapon, 3 TakeAmmo, 4 Subdue, 5 Verify, 6-12 vehicle
// (Drive, Ride, Pilot, Use, Take, Hijack, Board), 13 ClimbVehicle, 14
// EnterVehicle, 15 ExitVehicle, 16 script text (player +0x94), 17
// StopGrapple, 18 StowHVT. The on-foot press (ControllerPlayer_UpdateOnFoot)
// acts on ids 1-3, 6-14, 16, 17 only.
namespace context_action {
inline constexpr int kPickupWeapon = 2, kTakeAmmo = 3, kStowHvt = 18, kCount = 19;
}  // namespace context_action

// Player_SetContextAction: ESI = player, EAX = target, stack = id, ret 4
// (reimplemented: reimpl/player/context_action.hpp). One call site, 0x006a093e
// in Player_FrameUpdate, after the PlayerModes' offers.
inline constexpr Function<void(uint8_t *player, uint32_t target, int id)> Player_SetContextAction{
    "Player_SetContextAction", 0x006a0be0u, {ESI, EAX, STK}, Pops{4}};

// Its callees and data.
// Text with the target's name: "[ContextAction.<Name>Name:[0x%08X]]" (format
// arg = the name's localization hash), by id.
using g_ContextActionNameText = GlobalArray<const char *const, 0x00dfccd8u, context_action::kCount + 1>;
// Text without a name, by id.
using g_ContextActionText = GlobalArray<const char *const, 0x00dfcd28u, context_action::kCount>;
// The HUD script's context-action callback (a Lua reference at +0x14).
using g_ContextActionMessage = Global<void *, 0x00e8fafcu>;
// Sends the prompt to the HUD script: stdcall(callback, player +0x1c, id),
// EDI = text (or null), ret 0xc.
inline constexpr Function<void(const char *text, void *callback, uint32_t handle, int id)> ContextActionMessage_Send{
    "ContextActionMessage_Send", 0x004b2ad0u, {EDI, STK, STK, STK}};
// Withdraws the previous prompt: stdcall(callback, player +0x1c, old id), ret 0xc.
inline constexpr Function<void(void *callback, uint32_t handle, int id)> ContextActionMessage_Remove{
    "ContextActionMessage_Remove", 0x004b2ba0u, {STK, STK, STK}};
// EAX = id -> AL: a vehicle action (6, 7, 8-14) whose name comes from
// FUN_0069b720. Thunk lazily patched to native 0x004d47d0.
inline constexpr Function<bool(int id)> ContextAction_IsVehicle{"ContextAction_IsVehicle", 0x0069b6e0u, {EAX}};
// cdecl(human): thunk (slot 0x024d7c9c, lazily patched to native 0x02508390,
// role not yet established). The original
// looks the name up with whatever EAX holds after it (its result, or the
// target EAX held before if the stub preserves it), so EAX is passed in too.
inline constexpr Function<uint32_t(uint32_t eax_in, uint32_t human)> FUN_0069b720{
    "FUN_0069b720", 0x0069b720u, {EAX, STK}};

// ---- the aim ray (docs/reverse_engineering/player_input.md#aim-ray) ----------

// Player_UpdateAimRay: stdcall(player, out aim point = player +0x124, dt),
// ret 0xc; one call site, 0x006a09f6 in Player_FrameUpdate, after the mode's
// controller. Reimplemented: reimpl/player/aim_ray.hpp.
inline constexpr Function<void(uint8_t *player, float *aim_point, float dt)> Player_UpdateAimRay{
    "Player_UpdateAimRay", 0x006a25c0u, {STK, STK, STK}, Pops{0xc}};

// Its callees and data.
// The raycast system (async queries; byte +0x5c89c = off, u16 +0x5c860 = the
// sequence of the query whose result is ready).
using g_RaycastSystem = Global<uint8_t *, 0x01174034u>;
inline constexpr uintptr_t kRaycastOff = 0x5c89c, kRaycastSeq = 0x5c860;
// The camera manager the aim reads (+0x20 = g_CameraTable: 5 slots x 0x620;
// a slot's +0 = its active entry, entries 0x70 apart from +0x10: a 4x4-row
// matrix (right, up, forward, position) at +0x10, near +0x50, fov +0x58).
using g_pCameraManager = Global<uint8_t *, 0x011751b0u>;
using g_TwoPi = Global<float, 0x00d2ea5cu>;
using g_StickyTargetTime = Global<float, 0x00dfcd74u>;  // 0.33 s
// Clears a raycast result record (>= 0x74 bytes). ECX = record.
inline constexpr Function<void(void *result)> RaycastResult_Init{"RaycastResult_Init", 0x00408af0u, {ECX}};
// The finished query's result: EAX = query handle, ECX = system, EDI =
// result record; AL = got it. Thunk (slot lazily patched to native 0x004e5830).
inline constexpr Function<bool(uint32_t query, void *system, void *result)> Raycast_GetResult{
    "Raycast_GetResult", 0x00409800u, {EAX, ECX, EDI}};
namespace raycast_result {
inline constexpr uintptr_t kEnd = 0x0c;     // vec3: the point reached (nothing hit)
inline constexpr uintptr_t kHitPos = 0x54;  // vec3: the hit point
inline constexpr uintptr_t kKey = 0x64;     // 6 bytes: the hit body's key (Raycast_GetHitBodyRecord)
inline constexpr uintptr_t kObject = 0x6c;  // u32: the object hit, 0 = none
inline constexpr uintptr_t kPart = 0x70;    // u32: the hit part (PhysicsActor_FindPart)
inline constexpr size_t kSize = 0x74;
}  // namespace raycast_result
// Issues an async raycast start -> end ignoring `ignore`: EDI = system, EDX =
// start, ECX = end, stdcall(0, 0x223f6fda, ignore, 1, 0), ret 0x14 -> the
// query handle.
inline constexpr Function<uint32_t(void *system, const float *start, const float *end, uint32_t a1, uint32_t type,
                                   uint32_t ignore, uint32_t a4, uint32_t a5)>
    Raycast_Issue{"Raycast_Issue", 0x00409600u, {EDI, EDX, ECX, STK, STK, STK, STK, STK}};
// A singleton getter (the first call initialises it); the result is unused here.
inline constexpr Function<void *()> FUN_00638610{"FUN_00638610", 0x00638610u};
// The hit body part: EDX = physics actor, stdcall(part id), ret 4. Thunk
// (slot lazily patched to native 0x00528650).
inline constexpr Function<void *(void *actor, uint32_t part)> PhysicsActor_FindPart{"PhysicsActor_FindPart", 0x004336a0u, {EDX, STK}};
// ECX = &key (6 bytes), stdcall(part), ret 4 -> a record (+0x20 used) or 0.
inline constexpr Function<uint8_t *(const void *key, void *part)> Raycast_GetHitBodyRecord{"Raycast_GetHitBodyRecord", 0x0041d4d0u, {ECX, STK}};
// ECX = that record's +0x20, EDI = the hit object's pose record -> the human
// it belongs to. Thunk (slot lazily patched to native 0x004cefd0).
inline constexpr Function<uint32_t(uint32_t v, const uint8_t *owner)> FUN_00690c90{
    "thunk_FUN_025679a0", 0x00690c90u, {ECX, EDI}};
// 16-float copy (a 4x4-row matrix): ECX = src, EAX = dst.
inline constexpr Function<void(const float *src, float *dst)> Matrix_Copy3x4{"Matrix_Copy3x4", 0x00836120u, {ECX, EAX}};
// The aim lock's point (200 m toward its target): EAX = player,
// stdcall(lock, out), ret 8 -> out.
inline constexpr Function<float *(uint8_t *player, void *lock, float *out)> PlayerAimLock_GetPoint{
    "PlayerAimLock_GetPoint", 0x006aa4a0u, {EAX, STK, STK}};
// The raycast's start along the ray, past the character: EAX = ignore
// handle, stdcall(player, out start point, out distance), ret 0xc; the
// distance is the horizontal origin -> character distance over the ray's
// cosine pitch, clamped to 2..40 (else 2).
inline constexpr Function<void(uint32_t ignore, uint8_t *player, float *start, float *dist)> Player_AimRayStart{
    "Player_AimRayStart", 0x006a3540u, {EAX, STK, STK, STK}};
// The amortised screen-space target scan (World_ProjectToNdc with the
// camera; depth gated along the ray): stdcall(player, min distance), ret 8
// -> the target, 0 = none.
inline constexpr Function<uint32_t(uint8_t *player, float min_dist)> Player_ScanAimTarget{
    "Player_ScanAimTarget", 0x006a2bd0u, {STK, STK}};
// Whether target is a valid sticky (grapple) target: stdcall(player, target,
// the human's record of store 0x017bd848), ret 0xc.
inline constexpr Function<bool(uint8_t *player, uint32_t target, void *record)> Player_ValidateAimTarget{
    "Player_ValidateAimTarget", 0x006a23c0u, {STK, STK, STK}};
inline constexpr uintptr_t g_Store_017bd848 = 0x017bd848u;
// The object a character rides in: PoseStore_HandleToSlot's index in
// g_Rel_RuntimePhysicalLink_ChildTable (weapons.hpp) ->
// g_Rel_RuntimePhysicalLink_Parents[g_Rel_RuntimePhysicalLink_ChildSlots[index]].
using g_Rel_RuntimePhysicalLink_Parents = Global<const uint32_t *, 0x00df8154u>;
using g_Rel_RuntimePhysicalLink_ChildSlots = Global<const int32_t *, 0x00df8174u>;

}  // namespace mc2vr::game
