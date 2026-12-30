// HudWeapons_PollChanged (0x005f0080) — reimplementation.
//
// STATUS: transcribed (2026-12-24) from the disassembly; not live-verified yet.
// Ghidra plate: HudWeapons_PollChanged. Notes: docs/hud.md "Reticle",
// docs/reverse_engineering/gui_scripts.md.
// Original: thiscall(state; two unread stack words), ret 8 -> AL. Slot +8 of
// the reticle state (game::ReticleState): finds the owner's current,
// holstered and secondary weapons (the runtime inventory, else
// Inventory_PickNextPrimary) and sets a dirty bit for each that changed;
// Reticle_UpdateState then publishes them to the HUD scripts
// (GuiWeaponEquippedUpdate). Entry: game::HudWeapons_PollChanged
// (hooks/reimpl.cpp).
//
// VR: whether the current gun is hand-aimed (weapons::hand_aimed: the HMD in
// use, the VR player on foot or holding it in a tracked hand) is part of what
// the HUD shows of it, so a change of it marks the current gun changed too
// and the event goes out again. The reticle script (assets/scripts/
// MrxGuiHudReticle.lua) asks Vr.IsHandAimed when it handles that event.
// Per-hand data (weapons::hud_hand_guns: the HMD in use, the VR player's
// HUD): a change of either hand's gun (or per-hand data starting or stopping)
// marks the current gun changed too, so a full event goes out; when per-hand
// data starts or stops it also marks the secondary changed so both stock
// Explosives and Explosives VR refresh visibility, icon, and name.
// Reticle_UpdateState (reimpl/hud/reticle_state.hpp) publishes the hands'
// guns. The last seen hand-aim state and hands are the object's VR members
// (ReticleStateVr, our ReticleState_Create), compared like the stock fields.
//
// Calls (original): PoseStore_HandleToSlot, ComponentStore_Find,
// Inventory_PickNextPrimary (thunk, lazily patched native).
#pragma once

#include <cstdint>

#include "game/hud.hpp"

namespace mc2vr::reimpl {

bool HudWeapons_PollChanged(game::ReticleState *self, uint32_t a, uint32_t b);

} // namespace mc2vr::reimpl
