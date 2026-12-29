// Inventory_SwitchSecondary (0x00527d50) — reimplementation: the instant
// secondary switch (explosives). Plus the VR secondary slot's rules
// (docs/secondary_slot.md), which the inventory reimplementations share: the
// availability of a secondary and the one dock.
//
// STATUS: transcribed (2026-12-26) from the disassembly; not live-verified
// yet. Ghidra plate: Inventory_SwitchSecondary. Notes:
// docs/reverse_engineering/explosives.md ("Selection and the cycle"),
// docs/secondary_slot.md.
//
// Inventory_SwitchSecondary: cdecl(human, weapon | 0 = the next one) -> AL.
// Callers: Inventory_GiveLoadout (x3: the loadout's secondary),
// LuaHuman_EquipWeapon / StowWeapon, LuaInventory_EquipWeapon, the
// controller's D-pad (ControllerPlayer_UpdateOnFoot 0x0069de9b), net
// FUN_006f9360; the VR secondary slot's cycle calls ours directly. Entry:
// game::Inventory_SwitchSecondary (hooks/reimpl.cpp).
//
// Refused while the inventory is locked or a busy weapon isn't a reloading
// gun (inventory::ready). old = inv +4, Inventory_Unequip(old) (a type 1
// stays where it is; a kept temporary with flag 8 is destroyed). weapon 0:
// next = inv +0x10, else the picker Inventory_PickNextPrimary(1, 0, old); a
// kept old link (flag 4) instead swaps +0x10 / +0x14 unless +0x10 carries
// the label 0xCAF30DA8 (g_Rel_ObjectLabel). weapon given: +0x10 / +0x14
// swapped unless +0x10 is it, +0x10 = weapon if empty. Nothing to switch to:
// +4 / +0x10 swapped when old was unequipped (the selection becomes empty;
// a second switch selects old again), refused. Else +4 = +0x10, +0x10 =
// +0x14 (or old), +0x14 = old (a 3-cycle), Inventory_PutInHand(new, 1), its
// trigger bit cleared. No ammo check anywhere: an empty explosive is
// selectable.
//
// VR (the secondary slot, docs/secondary_slot.md): every change of the selection re-places the
// secondaries it concerns by the dock rule (Inventory_PlaceSecondary): the
// old one leaves the dock, then the new one takes it if available. The stock
// switch moves no secondary (PutInHand skips the hand attach for type 1).
//
// Calls (original): ComponentStore_Find, Weapon_ReleaseTrigger,
// Relation_FindRecord, Inventory_Unequip, Inventory_PickNextPrimary,
// Inventory_PutInHand. Writes: RuntimeInventory +4, +0x10, +0x14;
// RuntimeWeapon +0x26 (the new one's trigger bit), +0x32 (busy reload). VR:
// the secondaries' EquipmentLink +4, physical links, hidden bits.
#pragma once

#include <cstdint>

namespace mc2vr::reimpl {

bool Inventory_SwitchSecondary(uint32_t human, uint32_t weapon);

// ---- the VR secondary slot's rules (not original functions) ----

// Whether a secondary of human's can be used now, by the engine's own
// state: a thrown weapon by Weapon_CanFire's ammo test (inventory::
// thrown_has_ammo: reserve, infinite, owner); a trigger weapon (the C4
// detonator) while it has something to set off (Secondary_TriggerTargets >
// 0: in the stock game it appears only with C4 out). The stock game has no
// such rule (its cycle and selection take empty ones); the VR secondary slot offers,
// cycles to and docks only available secondaries.
bool Secondary_Available(uint32_t human, uint32_t weapon);
// A trigger weapon's targets: the rows TriggerEvent_Dispatch would fire for
// it now, i.e. the projectile-owner relation's rows under its own
// TriggerName (its WeaponTrigger row) thrown by human, or any thrower's with
// bBroadcast. The C4 detonator's TriggerName is the key every thrown
// projectile gets, so a grenade in flight or a placed mine counts too (it
// would go off as well). -1 = not a trigger weapon.
int Secondary_TriggerTargets(uint32_t human, uint32_t weapon);
// The one dock: a secondary (Equipment type 1) takes an EquipmentDock only
// while it's human's selected secondary (inv +4) and available. The
// placements (Inventory_AttachToHardpoint's holster branch,
// Inventory_AttachToHolster) give every other secondary the stock no-slot
// state (parent 0, hidden, link +4 = 0). One shared dock record serves all
// secondaries (assets/rigs/player_gear.toml).
bool Secondary_Docks(uint32_t human, uint32_t weapon);
// Re-places a secondary by the dock rule (Inventory_AttachToHolster), at the
// selection's transitions (the switch, the equip) and when its availability
// changes (the secondary slot provider). A docked one gets the visibility the
// inventory's current mode gives it (inv +0x28: hidden in mode 1 or while
// locked), what Inventory_SetWeaponVisibility would apply on its next run
// (it runs only on state-change events).
void Inventory_PlaceSecondary(uint32_t human, uint32_t weapon);

} // namespace mc2vr::reimpl
