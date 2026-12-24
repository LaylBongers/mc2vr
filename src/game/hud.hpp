// The game's HUD drawing called from RenderShell_EndSubView
// (docs/reverse_engineering/gui_renderer.md; Ghidra plates). These emit
// ordinary draw records during the scene build.
#pragma once

#include <cstddef>
#include <cstdint>

#include "game/function.hpp"
#include "game/global.hpp"

namespace mc2vr::game {

using DAT_01174cdc = Global<uint8_t *, 0x01174cdcu>;  // +0x63 u8: the HUD draws this frame
// The GUI manager (docs/reverse_engineering/gui_widgets.md): +0x60 screen info,
// +0x68 widget table, +0x6c the world-marker / HUD context; the GUI's ESI input.
using g_GuiMgr = Global<uint8_t *, 0x01174fb0u>;
constexpr uintptr_t kHudEnabledFlag = 0x63;
constexpr uintptr_t kHudContext = 0x6c;

// The depth-tested world icons (vehicle entry, pickups, objectives).
inline constexpr Function<void(void *ctx, uint32_t view)> Hud_DrawWorldMarkers{"Hud_DrawWorldMarkers", 0x0060f610u,
                                                                               {STK, STK}};
inline constexpr Function<void(void *ctx, uint32_t view)> Hud_DrawOffscreenIndicators{"Hud_DrawOffscreenIndicators", 0x0060fe20u, {STK, STK}};
inline constexpr Function<void(uint32_t view)> Bink_DrawOverlays{"Bink_DrawOverlays", 0x00709890u, {STK}};
// Caches the current view's W/H as the GUI screen info ([mgr+0x60]+4/+8) and,
// if they changed, queues the Lua NewScreenWidth/Height event (Ghidra plate).
// mgr = g_GuiMgr; `ret 4`.
inline constexpr Function<void(uint8_t *mgr)> GuiMgr_OnScreenResize{"GuiMgr_OnScreenResize", 0x00609ef0u, {STK}};
// The GUI (-> mrxgui manager -> Scaleform).
inline constexpr Function<void(uint8_t *esi, uint32_t view)> GuiMgr_DrawView{"GuiMgr_DrawView", 0x00609d80u, {ESI, STK}};

// ---- the reticle state (Ghidra plates: ReticleState_Create, HudWeapons_PollChanged,
// Reticle_UpdateState; docs/reverse_engineering/gui_scripts.md) ----

// The HUD's weapon tracker behind the reticle: 0x40 bytes from the factory
// ReticleState_Create (0x005f04f0), vtable 0x00bbb320 (+8 HudWeapons_PollChanged,
// +0xc Reticle_UpdateState, +0x10 the deleting destructor).
struct ReticleState {
    uint8_t x00[0x24];
    uint32_t owner;      // +0x24 the human whose weapons the HUD shows
    uint32_t current;    // +0x28 the current gun
    uint32_t holstered;  // +0x2c
    uint32_t secondary;  // +0x30 the explosives category
    uint8_t x34[4];
    uint8_t dirty;       // +0x38 bit 0 current, 1 holstered, 2 secondary changed (Reticle_UpdateState publishes)
    uint8_t x39[0x40 - 0x39];
};
static_assert(offsetof(ReticleState, owner) == 0x24 && offsetof(ReticleState, dirty) == 0x38 &&
              sizeof(ReticleState) == 0x40);
inline constexpr uint8_t kReticleDirtyCurrent = 1, kReticleDirtyHolstered = 2, kReticleDirtySecondary = 4;

// HudWeapons_PollChanged (0x005f0080..0x005f01a1, vtable slot +8): thiscall
// (ECX = state; two stack words, unread), ret 8 -> AL: any dirty bit set.
// Reimplemented (reimpl/hud/hud_weapons_poll.hpp).
inline constexpr Function<bool(ReticleState *self, uint32_t a, uint32_t b)> HudWeapons_PollChanged{
    "HudWeapons_PollChanged", 0x005f0080u, {ECX, STK, STK}, Pops{8}};
// The table HudWeapons_PollChanged looks the owner up in (PoseStore_HandleToSlot's
// ESI) and its row arrays: an owner whose row is set shows inventory +8 as its
// current gun (role unknown; the ride table at 0x00df8160 has the same shape).
inline constexpr uintptr_t g_Table_00df7458 = 0x00df7458u;
using g_Table_00df744c = Global<const uint32_t *, 0x00df744cu>;
using g_Table_00df746c = Global<const int32_t *, 0x00df746cu>;

// Hud_DrawQuad (0x00617c70) draws every world-marker quad. It is not
// reimplemented: its material check is a SecuROM VM thunk (0x006188f0 ->
// 0x0255e420) that crashed when called from our code (presumably it reads its
// caller's frame). hooks/hud.cpp observes it instead.

} // namespace mc2vr::game
