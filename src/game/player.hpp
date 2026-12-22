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
inline constexpr uintptr_t kPadState = 0x40;     // PadState* (the binding at +0x38: +8 = pad)
inline constexpr uintptr_t kActionId = 0x88;     // i32 context action (2 PickupWeapon, 3 TakeAmmo)
inline constexpr uintptr_t kActionTarget = 0x8c; // u32 handle
inline constexpr uintptr_t kActionText16 = 0x94; // char[]: action 16's text
inline constexpr uintptr_t kGrappleArmed = 0x158;// u8: 0 = grapple prompts get the [neut] prefix
inline constexpr uintptr_t kNearbyCount = 0x468; // i32: nearby pickup candidates
inline constexpr uintptr_t kNearby = 0x46c;      // u32[]: their handles
inline constexpr uintptr_t kCinematicMode = 0x1b4;// PlayerModeScript* while in cinematic mode (Player_SetCinematicMode), else 0
}  // namespace player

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
// cdecl(human): a VM stub (slot 0x024d7c9c, never seen patched). The original
// looks the name up with whatever EAX holds after it (its result, or the
// target EAX held before if the stub preserves it), so EAX is passed in too.
inline constexpr Function<uint32_t(uint32_t eax_in, uint32_t human)> FUN_0069b720{
    "FUN_0069b720", 0x0069b720u, {EAX, STK}};

}  // namespace mc2vr::game
