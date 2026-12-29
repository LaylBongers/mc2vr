// Inventory_EquipWeapon (0x0052a490), Inventory_DrawWeapon (0x00527950),
// Inventory_SetPrimaryInstant (0x00527b70), Inventory_DrawPending (0x00527810)
// — reimplementation: the ways a weapon gets into the hand.
//
// STATUS: transcribed (2026-12-22) from the disassembly; not live-verified yet.
// Ghidra plates: the four names. Notes:
// docs/reverse_engineering/weapon_inventory.md ("Give, remove, draw and
// holster paths"), docs/weapons.md.
//
// VR: only the player draws a VR slot gun (weapons::place_in_slot's guns:
// the local player's, Equipment type 0, not a temporary link). The engine's
// own draws of the VR player's guns become holsters or nothing:
//   - Inventory_EquipWeapon from game code (the pickup commit): a VR slot gun
//     not in hand (neither inv +0 nor link flag 1) is holstered through the
//     placement (a VR slot) instead. A link already flagged in hand
//     (EquipmentLink_OnLoaded restoring the held gun after a load or a
//     hibernation wake) goes back into the hand: restoring, not drawing. VR's
//     grab and slot draw call Inventory_EquipWeaponByPlayer, the stock equip.
//   - Inventory_DrawWeapon (Lua EnableWeapons, the instant temporary removal,
//     the network; Inventory_DrawPending and Inventory_SetPrimaryInstant):
//     no draw for the VR player; its pending-draw / switching flags (2, 4)
//     are cleared, the picked gun stays where it is.
//   - Inventory_SetPrimaryInstant (the give's bInHand): nothing for the VR
//     player (the stock one unequips the hand and writes inv +0
//     unconditionally); the given gun stays in its VR slot.
//   - Inventory_DrawPending (after an animated holster, the picker, Lua
//     EquipWeapon): refused for the VR player before the equip action plays,
//     flags 2 / 4 cleared.
// Two hands (docs/weapons.md "Two hands"): Inventory_EquipWeapon puts a VR
// slot gun into one hand: the player's equip names it, an engine re-equip of
// a link flagged in hand takes the hand its record names (the VR hand bit in
// the hand record in the EquipmentLink padding, weapons::link_hand). The gun that hand held is
// the one re-holstered (the stock equip re-holsters inv +0, which may be the
// other hand's gun); the other hand's gun stays in hand. The busy check is
// per weapon (inventory::ready_for: the other hand's busy gun doesn't
// refuse). The hand attach takes the hand's hardpoint
// (weapons::hand_hardpoint: right = Equipment +0x10, bone 83; left = the left
// palm helper FA761573, bone 61) with the same local pose (the left palm's
// frame is the right one's mirror image, so the identity grip mirrors the
// hold). inv +0 = the new gun (the active gun).
// The secondary slot (docs/secondary_slot.md): a secondary without a hand hardpoint (grenade,
// C4; also a kept temporary, link flags 2 | 4: the C4 detonator
// Inventory_EquipTemporaryWeapon equips after a C4 throw) is placed by the
// dock rule (Inventory_PlaceSecondary, inventory_secondary.hpp) instead of
// the stock parent-0 attach: the secondary it replaces leaves the one dock,
// then it takes the dock if available; else the stock hidden no-slot state.
// The VR player's designator (a temporary primary: Inventory_EquipTemporary
// Weapon's equip, a temporary link) goes into the hand the support slot named
// before activating it (weapons::expect_temporary; else the right hand), and
// like a VR slot gun displaces only that hand's gun; inv +0 = the designator
// (stock). Every equip into a VR hand writes the hand record
// (weapons::take_in_hand) before the attach reads it.
//
// Inventory_EquipWeapon: cdecl(human, weapon, link) -> AL. Callers: the pickup
// commit 0x00529a43 (result ignored), Inventory_EquipTemporaryWeapon
// 0x0052a038 / 0x00529faf (temporary links), EquipmentLink_OnLoaded 0x006672a7
// (0 -> it clears flag 1 and holsters itself). Entry: game::Inventory_EquipWeapon.
// Inventory_DrawWeapon: EAX = weapon | 0, cdecl(human, bAttach), void; its
// prologue jumps through the gate 0x0050f6d7 (ECX = the RuntimeInventory
// store from 0x024db2c8). Callers: Inventory_DrawPending, Inventory_SetPrimary
// Instant (ours call it directly), FUN_006fc660 (net), LuaHuman_SetWeapons
// Enabled (.securom push-call 0x024df151), Inventory_RemoveTemporaryWeapon
// (.securom tail jmp 0x032700da). Entry: game::Inventory_DrawWeapon.
// Inventory_SetPrimaryInstant: cdecl(human, weapon | 0), void. Callers:
// Inventory_GiveWeapon (0x00527cd3, tail jmp 0x00527d00). Entry:
// game::Inventory_SetPrimaryInstant.
// Inventory_DrawPending: cdecl(human) -> AL. Callers: Inventory_OnHolsterDone
// 0x005277ed, Inventory_SwitchPrimary (ours calls it directly),
// LuaHuman_EquipWeapon 0x005be440. Entry: game::Inventory_DrawPending.
//
// Deviations: the equip's local pose starts zeroed (uninitialised stack in
// the original; only its change serial differs). The equip of a secondary
// clears the in-hand flag of the PRIMARY's link (inv +0) when replacing
// another secondary: the original's, kept.
//
// Calls (original): ComponentStore_Find, Weapon_ReleaseTrigger,
// Relation_FindRecord, Inventory_AttachToHolster, Object_GetHardpointLocal
// Matrix, Matrix_MakeWorldToView, FUN_00823400, Object_GetSceneInstance, Physics_GetActor
// (+ vt 0x20), Relation_Set, Weapon_SetOwner, EventQueue16_Post,
// Inventory_PickNextPrimary, Inventory_PutInHand, Inventory_OnHolsterDone,
// Inventory_DrawWeapon, Relation_GetRecordOrDefault, thunk_FUN_02560ca0, EventQueue12_Post.
// Writes: RuntimeInventory +0, +4, +0xc, +0x10, +0x14, +0x24, +0x2c;
// RuntimeWeapon +0x32 (busy); EquipmentLink +4, +8; the RuntimePhysicalLink
// record; instance +0x10 bit 0; DAT_0198d180.
#pragma once

#include <cstdint>

namespace mc2vr::reimpl {

bool Inventory_EquipWeapon(uint32_t human, uint32_t weapon, uint8_t *link);
// The equip the player asks for (VR's grab and slot draw) into hand
// (weapons::kLeftHand / kRightHand): the stock equip, without the VR
// holster-instead rule game code's equips get.
bool Inventory_EquipWeaponByPlayer(uint32_t human, uint32_t weapon, uint8_t *link, int hand);
void Inventory_DrawWeapon(uint32_t weapon, uint32_t human, bool attach);
void Inventory_SetPrimaryInstant(uint32_t human, uint32_t weapon);
bool Inventory_DrawPending(uint32_t human);
// Inventory_EquipTemporaryWeapon's refusal checks (body 0x00529e98), factored
// out read-only: false while the inventory is locked (flags 8), a busy weapon
// (inv +0x20) isn't a reloading gun, a switch is pending (flags 6) or an
// equip action plays (inv +0x24), or the human's action-graph state (rel
// 0x00df8990 record +8) is 0x03caa640, 0x3eb62604 or 0x9dfc6a70. The VR
// support slot offers its activation only while this holds, as the stock
// controller gates the support menu's opener.
bool Inventory_CanEquipTemporaryWeapon(uint32_t human);

} // namespace mc2vr::reimpl
