// Reticle_UpdateState (0x005f01b0) — reimplementation.
//
// STATUS: transcribed (2026-12-24) from the disassembly; not live-verified yet.
// Ghidra plate: Reticle_UpdateState. Notes: docs/hud.md "Reticle",
// docs/hand_panels.md "Per-hand data", docs/reverse_engineering/gui_scripts.md.
// Original: slot +0xc of the reticle state (game::ReticleState), thiscall
// (state; the event's &L, an unread word), ret 8. Publishes what
// HudWeapons_PollChanged marked dirty as the GuiWeaponEquippedUpdate vars:
// the current gun (uNewCurrentGun, sReticleType, sReticleHealthType,
// uReticleTexture, bReticleCrosshair, uNewCurrentGunGuid, the lock-on radius
// or the stinger reticle size) and the explosive (uNewCurrentExplosive).
// Entry: game::Reticle_UpdateState (hooks/reimpl.cpp).
//
// ReticleState_Create (0x005f04f0) is reimplemented too: it allocates the
// stock object followed by the VR members (ReticleStateVr), set like the
// stock fields; HudWeapons_PollChanged compares against them as it does
// against the stock +0x28..+0x30 (one publisher per script subscription,
// game/hud.hpp "script event publishers").
//
// VR: the secondary dirty branch also publishes uNewCurrentExplosiveGuid
// (the secondary weapon's handle, for the VR secondary panel's weapon name).
// While per-hand data applies (the object's hands, as
// HudWeapons_PollChanged read them: the HMD in use, the VR player's HUD),
// every event also carries uLeftHandGun / uLeftHandGunGuid
// / uRightHandGun / uRightHandGunGuid: each hand's gun as uNewCurrentGun /
// uNewCurrentGunGuid are published (an empty hand: the stock no-gun values,
// number 0 and guid 0).
//
// Calls (original): GuiVarTable_Begin / _Store / _End and the number, bool and
// string setters (native; see game/hud.hpp), ComponentStore_Find,
// Relation_GetRecordOrDefault, Float_TanTable, Camera_BuildProjection,
// D3DXVec4Transform. The light-userdata setter (0x0059f570, a lazily patched
// VM-entry slot only this function and LuaVehicle_GetSeatParams call) is
// transcribed from its native target (0x024fb830) instead of being
// first-called from our code.
#pragma once

#include <cstddef>
#include <cstdint>

#include "game/hud.hpp"

namespace mc2vr::reimpl {

// The publisher as our factory allocates it: the stock object, then the VR
// members (what HudWeapons_PollChanged last saw of the hands).
struct ReticleStateVr {
    game::ReticleState stock;
    uint32_t vr_magic;      // kVrMagic: allocated by our factory
    bool hands_applies;     // weapons::hud_hand_guns
    bool hand_aimed;        // weapons::hand_aimed(current gun)
    uint8_t pad[2];
    uint32_t hand_gun[2];   // weapons::kLeftHand, kRightHand; 0 = empty
    static constexpr uint32_t kVrMagic = 0x52564552u;  // 'REVR'
};
static_assert(offsetof(ReticleStateVr, vr_magic) == 0x40 && sizeof(game::ReticleState) == 0x40);

// The VR members of a publisher (fatal if our factory didn't allocate it).
ReticleStateVr *reticle_vr(game::ReticleState *self);

void *ReticleState_Create();
void Reticle_UpdateState(game::ReticleState *self, game::LuaState *const *lua, uint32_t b);

} // namespace mc2vr::reimpl
