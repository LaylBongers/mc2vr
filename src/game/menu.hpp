// Menu flow states, mouse/cursor globals and Bink MovieWidget slots
// (docs/reverse_engineering/menus.md; Ghidra plates: g_GameFlowState,
// g_MouseInput, g_PauseFlashWidget, g_PdaActivePlayer, MovieWidget_Draw).
#pragma once

#include <cstddef>
#include <cstdint>

#include "game/function.hpp"
#include "game/global.hpp"
#include "game/gui.hpp"

namespace mc2vr::game {

// Active GameFlowState* inside g_InGameShellState: vtbl +0x00, uint32 hash +0x04.
using g_GameFlowState = Global<const uint8_t *, 0x01174c7cu>;

namespace game_flow {
inline constexpr uintptr_t kHashOffset = 0x04;
inline constexpr uint32_t kShell = 0x51bff7b1u;       // front-end main menu
inline constexpr uint32_t kInGame = 0x57b5e35au;      // gameplay (and in-game NPC/shop dialogs)
inline constexpr uint32_t kPause = 0xc8192fe5u;       // escape / pause menu
inline constexpr uint32_t kPda = 0xfa62754eu;         // PDA menu
inline constexpr uint32_t kModalShell = 0x9ac591fbu;  // modal shell dialog
inline constexpr uint32_t kLoading = 0x96fb0f27u;
inline constexpr uint32_t kStreaming = 0x7e289119u;
inline constexpr uint32_t kPrecache = 0xed87e746u;
inline constexpr uint32_t kAttract = 0xee0915fcu;
inline constexpr uint32_t kIntro = 0xb8cb300cu;
}  // namespace game_flow

// Dedicated menu globals.
using g_PauseFlashWidget = Global<void *, 0x01174f4cu>;    // Pause FlashWidget* (SetFlashPauseMenu)
using g_PdaActivePlayer = Global<void *, 0x01175120u>;     // Player* while PDA is open (SetPlayerPDAWidget)
using g_PdaRegisteredWidget = Global<Widget *, 0x017baa90u>;  // active PDA FlashWidget* (LuaGuiInternal_RegisterForPdaUpdate 0x005bc720 -> PdaMap_Register, cleared by PdaMap_Unregister_Body)
using g_WorldPaused = Global<uint8_t, 0x01174a8du>;        // world dt pause flag
using g_SoundSystem = Global<uint8_t *, 0x01174f7cu>;      // SoundSystem* (0x01537668; GameFlowPause/Pda_OnEnter, SoundSystem_Update)
using g_UiMouseEnabled = Global<uint8_t, 0x01174f2fu>;     // Shell / ChangeShellState cursor & 2D hover gate
using g_ActivePadIndex = Global<int32_t, 0x01174a6cu>;     // active pad 0..3 (-1 on disconnect)
inline constexpr uint32_t kPlayerPdaWidgetId = 0x390u;     // SetPlayerPDAWidget root widget uId

namespace sound_system {
inline constexpr uintptr_t kPaused = 0x30;        // uint8: world audio paused (SoundSystem_SetWorldPaused)
inline constexpr uintptr_t kPausedByFlow = 0x31;  // uint8: audio paused by zero world dt while armed
inline constexpr uintptr_t kPauseOnZeroDt = 0x32; // uint8: armed by GameFlowPause/Pda_OnEnter; SoundSystem_Update pauses on dt<=0 and unpauses+clears on dt>0
}  // namespace sound_system

// Win32 / Scaleform / 2D-widget mouse globals (1920x1080 HUD layout space in VR).
using g_MousePosX = Global<int32_t, 0x01175024u>;
using g_MousePosY = Global<int32_t, 0x01175028u>;
using g_MouseButtonMask = Global<uint32_t, 0x0117502cu>;   // bit 0=LMB, 1=RMB, 2=MMB (NotifyMouseState)
using g_HoveredWidgetId = Global<int32_t, 0x01175034u>;    // 2D highlightable widget uId (Widget_CheckMouseHit)

// DirectInput8 mouse/cursor state block (MouseDevice_Poll 0x0082bfc0).
using g_MouseInput = Global<uint8_t *, 0x00ed3574u>;
namespace mouse_input {
inline constexpr uintptr_t kStaticBase = 0x00d6ba90u;  // static MouseInput instance polled by Input_UpdateMouse
inline constexpr uintptr_t kInvertY = 0x10;            // int32: 0 = negate deltaY
inline constexpr uintptr_t kMode = 0x18;               // int32: 0=mouselook, 2=UI cursor (decremented in Input_UpdateMouse)
inline constexpr uintptr_t kFrameFlag = 0x1c;          // uint8: zeroed at Input_UpdateMouse entry
inline constexpr uintptr_t kDevice = 0x20;             // embedded MouseDevice passed to MouseDevice_Poll (0x00d6bab0)
inline constexpr uintptr_t kDeltaX = 0x28;             // int32: DI8 frame delta X
inline constexpr uintptr_t kDeltaY = 0x2c;             // int32: DI8 frame delta Y
inline constexpr uintptr_t kButtonLmb = 0x30;          // uint8: 0=up, 1=just pressed, 2=just released, 3=held
inline constexpr uintptr_t kCursorVisible = 0x88;      // int32: requested Win32 hardware cursor visibility
}  // namespace mouse_input

// Bink overlay slots (4 x 0x16c at g_BinkOverlaySlots 0x017c54f0; MovieWidget_Play / Bink_DrawSlot).
inline constexpr uintptr_t g_BinkOverlaySlots = 0x017c54f0u;
namespace bink_slot {
inline constexpr uintptr_t kBase = g_BinkOverlaySlots;
inline constexpr uintptr_t kStride = 0x16cu;
inline constexpr uint32_t kCount = 4;
inline constexpr uintptr_t kHandle = 0x08;       // uint32 movie handle (matched against MovieWidget +0x138)
inline constexpr uintptr_t kRect = 0x10;         // int32[4]: x, y, w, h
inline constexpr uintptr_t kReady = 0x30;        // int32: 1 = decoded and ready to draw
inline constexpr uintptr_t kWidgetHandle = 0x138;// MovieWidget +0x138: movie handle
}  // namespace bink_slot

// ---- functions (Input_UpdateMouse & MovieWidget_Draw reimplementations) ----

inline constexpr Function<void(float dt)> Input_UpdateMouse{
    "Input_UpdateMouse", 0x004fda70u, {STK}, Pops{4}};
inline constexpr Function<void(void *device)> MouseDevice_Poll{
    "MouseDevice_Poll", 0x0082bfc0u, {ESI}};
inline constexpr Function<void *(uint32_t eax_zero, uint32_t ecx_zero, uint32_t size, uint32_t count)> Mem_PoolAlloc{
    "Mem_PoolAlloc", 0x0084ae70u, {EAX, ECX, STK, STK}};
inline constexpr Function<void(void *event, const char *key, const char *value)> GuiEvent_SetString{
    "GuiEvent_SetString", 0x0060d3a0u, {STK, STK, STK}};
inline constexpr Function<void(void *queue, void *event)> GuiMgr_QueueLuaEvent{
    "GuiMgr_QueueLuaEvent", 0x0060d4f0u, {ESI, STK}};

inline constexpr Function<void(Widget *w, void *screenInfo)> MovieWidget_Draw{
    "MovieWidget_Draw", 0x006219a0u, {ECX, STK}, Pops{4}};
inline constexpr Function<uint8_t *(uint32_t handle)> Bink_FindSlot{
    "Bink_FindSlot", 0x007097c0u, {EDX}};
inline constexpr Function<void(void *slot_plus_4)> Bink_DrawSlot{
    "Bink_DrawSlot", 0x0070a4d0u, {EDX}};

}  // namespace mc2vr::game
