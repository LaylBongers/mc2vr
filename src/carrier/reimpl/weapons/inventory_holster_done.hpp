// Inventory_OnHolsterDone (0x00527750) — reimplementation: the instant
// unequip and the end of an animated holster.
//
// STATUS: transcribed (2026-12-22) from the disassembly; not live-verified yet.
// Ghidra plate: Inventory_OnHolsterDone. Notes:
// docs/reverse_engineering/weapon_inventory.md (Operations: instant unequip),
// docs/weapons.md ("Two hands").
//
// cdecl(human, weapon | 0 = inv +0), void. Callers: Inventory_HolsterPrimary
// (0x0052773d), Inventory_SetPrimaryInstant (ours calls it directly),
// LuaHuman_SetWeaponsEnabled (mutated .securom), the holster-done message
// handler 0x0051bad0, net FUN_006fc660 (0x006fc69f), the VR stow and scene
// paths (vr/weapons.cpp, directly). Entry: game::Inventory_OnHolsterDone.
//
// Returns when the inventory is locked, or while a busy weapon (inv +0x20)
// isn't a reloading gun (a reloading one has its trigger released and its
// needs-reload bit cleared). Then Inventory_Unequip(weapon) (link flag 1
// cleared, the holster placement), inv flag 4 cleared; with flag 2 (holster
// then draw) Inventory_DrawPending runs and inv +0xc = the unequipped weapon
// (0 if the unequip failed); otherwise inv +0 = 0, inv +0xc = it.
//
// VR (two hands, weapons::other_hand_busy / weapons::other_hand_gun):
//   - the busy check is per weapon for the VR player: the OTHER hand's busy
//     gun (still firing) doesn't stop this hand's gun from being unequipped;
//   - inv +0 (the active gun) is cleared only when it is the weapon
//     unequipped, and then becomes the other hand's gun if one is in hand
//     (the stock function clears it whatever weapon it unequips).
// Every other human: the original's behaviour.
//
// Calls (original): ComponentStore_Find, Inventory_Unequip; ours:
// Weapon_ReleaseTrigger, Inventory_DrawPending. Writes: RuntimeInventory +0,
// +0xc, +0x2c; RuntimeWeapon +0x32 (busy).
#pragma once

#include <cstdint>

namespace mc2vr::reimpl {

void Inventory_OnHolsterDone(uint32_t human, uint32_t weapon);

} // namespace mc2vr::reimpl
