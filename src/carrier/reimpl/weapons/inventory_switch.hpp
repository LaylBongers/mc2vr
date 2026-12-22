// Inventory_SwitchPrimary (0x00527a30) — reimplementation.
//
// STATUS: transcribed (2026-12-22) from the disassembly; not live-verified yet.
// Inventory_DrawPending is called directly (reimplemented).
// Ghidra plate: Inventory_SwitchPrimary. Notes:
// docs/reverse_engineering/weapon_inventory.md, docs/weapons.md.
// Original: cdecl(human, weapon), AL. Callers: ControllerPlayer_UpdateOnFoot
// 0x0069db72 (RB, D-pad right), Weapon_ExecuteCommand (character command 8),
// LuaAirstrike_RemoveDesignator, FUN_005bf4d0 (Lua), FUN_006f9360 (network).
// Entry: game::Inventory_SwitchPrimary (hooks/reimpl.cpp).
//
// Switches the human's primary: to weapon, or (0) to the next one the picker
// chooses. Refuses while the inventory is locked, switching, holstering or
// busy (a busy weapon must be reloading; its reload is cancelled). With a gun
// in hand it holsters it with the stow animation (inv flags 2 | 4: draw the
// pending one when done), with an empty hand it draws the pending one.
//
// VR (weapons::picker_locked): refused for the VR player (the local
// player's character), except while a temporary weapon is in its hand (the
// airstrike designator: LuaAirstrike_RemoveDesignator removes it through
// here). Its weapons change only by grab, stow, draw and drop; the picker
// would play the stow animation, block firing (flag 4) and draw an arbitrary
// owned gun, including a slotted one. The designator's re-draw afterwards is
// refused by the reimplemented Inventory_DrawPending (inventory_draw.hpp).
//
// Calls (original): ComponentStore_Find, Weapon_ReleaseTrigger, FUN_006cda20,
// Inventory_PickNextPrimary, Inventory_HolsterPrimary, Inventory_DrawPending.
// Writes: RuntimeInventory +0xc, +0x2c; RuntimeWeapon +0x32 (busy weapon).
#pragma once

#include <cstdint>

namespace mc2vr::reimpl {

bool Inventory_SwitchPrimary(uint32_t human, uint32_t weapon);

} // namespace mc2vr::reimpl
