// Inventory_AttachToHardpoint (0x00527110) and Inventory_AttachToHolster
// (0x0052a290) — reimplementation: the holster placement.
//
// STATUS: transcribed (2026-12-22) from the disassembly; not live-verified yet.
// Ghidra plates: Inventory_AttachToHardpoint, Inventory_AttachToHolster.
// Notes: docs/reverse_engineering/weapon_attachment.md#holster-slots,
// docs/weapons.md.
//
// Inventory_AttachToHardpoint: EAX = Equipment | 0, EDI = weapon,
// cdecl(human, link | 0, bHolsterFree, bReholster), void. Callers:
// Inventory_GiveWeapon and the loadout Inventory_GiveLoadout (bHolsterFree),
// FUN_00666190 (deferred attach, bReholster), Inventory_Unequip (native
// 0x02974000; bHolsterFree), and the hand attaches (Inventory_PutInHand native
// 0x02976000, Inventory_ReattachHeldWeapons chunk 0x004d6c20; neither flag).
// Entry: game::Inventory_AttachToHardpoint.
//
// Inventory_AttachToHolster: EDI = weapon, cdecl(human, link), AL = 1. Its
// prologue's `jmp [0x024d2da4]` stands in for the stolen `sub esp,0xd8`
// (plaintext gate 0x004adbd0 -> body 0x0052a2a2). Callers:
// Inventory_EquipWeapon (the previous primary; ours calls it directly) and
// EquipmentLink_OnLoaded (x2). Entry: game::Inventory_AttachToHolster.
//
// Attach: parent = a hardpoint on the human, local = the inverse of the
// weapon's hardpoint, the EquipmentLink's +4 = parent, the RuntimePhysicalLink
// record (Relation_Set). Holster: the weapon's HolsterSlot (by +4, else the
// first free); none -> parent 0, identity, hidden. Hand: Equipment +0x10 /
// +0xc. Inventory_AttachToHardpoint also flags the link attach-pending (0x10)
// when the weapon has no instance record yet.
//
// VR (weapons::place_in_slot): a VR slot gun (the local player's, Equipment
// type 0, not a temporary link) being holstered takes no stock holster slot:
// it goes to a VR slot, recorded in its link (weapons.hpp), and gets the stock
// no-slot attach: parent 0, identity, hidden, +4 = 0. So slotted guns are
// invisible and in no holster, the state the engine's visibility pass leaves
// alone (it shows / hides only links with +4 != 0).
//
// VR (the secondary slot, docs/secondary_slot.md; Secondary_Docks): a secondary (Equipment
// type 1) takes an EquipmentDock only while it's the owner's selected,
// available secondary; any other gets the stock no-slot attach (parent 0,
// identity, hidden, +4 = 0). One dock record serves all secondaries, so the
// one docked is the one the secondary slot offers; the selection's transitions
// re-place them (Inventory_PlaceSecondary).
//
// Deviations: the original's local poses start in uninitialised stack (their
// change serials come out as garbage, partly the compiler overlapping them
// with the temporary's quaternion); ours start zeroed.
//
// Calls (original): ComponentStore_Find, Relation_FindRecord,
// Inventory_FindHolsterSlotByHardpoint, Inventory_FindFreeHolsterSlot,
// Object_GetHardpointLocalMatrix, Matrix_MakeWorldToView, FUN_00823400,
// Relation_Set, Object_GetSceneInstance, FUN_00528210 (temporary destroy, VM stub),
// Weapon_SetOwner.
// Writes: EquipmentLink +4, +8 (0x10); the RuntimePhysicalLink record;
// instance +0x10 bit 0; DAT_0198d180 bit 0. VR: the link's slot record
// (+9..+0xb).
#pragma once

#include <cstdint>

namespace mc2vr::reimpl {

void Inventory_AttachToHardpoint(const uint8_t *equipment, uint32_t weapon, uint32_t human, uint8_t *link,
                                 bool holster_free, bool reholster);
bool Inventory_AttachToHolster(uint32_t weapon, uint32_t human, uint8_t *link);

} // namespace mc2vr::reimpl
