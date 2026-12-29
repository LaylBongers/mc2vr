// The throw's and the detonation's engine steps that the stock game runs from
// animation events and action-state changes, as named helpers for the VR
// hands (docs/body_slots.md "Use"): a tracked hand has no GrabGrenade /
// ThrowGrenade / TriggerDetonator animation to drive them, so the body slots call
// them when the hand's trigger does. Each is one original block, transcribed;
// the VR deviation is only who calls it and when.
//
// STATUS: transcribed (2026-12-26) from the decompilation; the createexplosiveprop
// and throw-state steps live-verified as part of the secondary slot's throw (2026-12-26:
// grenades and C4 thrown, the detonator equipped); the detonation not yet
// (OPEN in docs/secondary_slot.md). Ghidra plates: Human_HandleInventoryMessage,
// Inventory_SpawnHeldProjectile, Human_OnActionStateChange,
// Player_DetonateWhileAirborne. Notes: docs/reverse_engineering/explosives.md.
//
// Human_CreateExplosiveProp(human, palm): the animation event
// createexplosiveprop (0x6ccca67d) as Human_HandleInventoryMessage handles
// it: Inventory_SpawnHeldProjectile(human) (with inv +0x1c empty and a busy
// thrown weapon: reserve -1, the projectile spawned from AmmoTemplate and
// linked to the bLeftHanded palm, inv +0x1c, rw +0x2c |= 2, the
// projectile-owner row; its fuse runs from now). VR: then re-linked to palm
// (the tracked hand's palm hardpoint; identity local, as the spawn's).
// Returns inv +0x1c (0: nothing spawned).
//
// Human_EnterThrowState(human, weapon): the block of
// Human_OnActionStateChange (0x0051c340) entering ThrowGrenadeIdle / Run /
// AIThrowGrenade from a non-throw state, for the thrown weapon: rw +0x2c &=
// ~3; a WeaponThrown TriggerTemplate (C4 -> the C4 Detonator) -> inv +0x20 =
// 0, Inventory_EquipTemporaryWeapon(human, tmpl, 0, 0, bKeep 1, bPull 0).
// The original reads the weapon from inv +0x20 (kept busy by the throw
// animation, rw +0x2c bit 0); the hand's release has no animation, so the
// weapon is passed. The original's AI branch (FUN_006cda20 false:
// FUN_00519680) isn't taken: the callers are the VR player's hands.
//
// Player_DetonateTrigger(human, weapon): Player_DetonateWhileAirborne's
// (0x0069e790) instant detonation without its gates (LB, airborne states):
// with inv +0x20 empty and a trigger weapon, the pull, the trigger branch of
// Weapon_FireShot (inlined there: rw +0x20 = 0, TriggerEventQueue_Post
// {owner, TriggerName, bBroadcast}: next frame TriggerEvent_Dispatch fires
// the targets), Weapon_ReleaseTrigger(weapon, -1, 0) (a kept link gets flag
// 8: the next switch away destroys it), inv +0x20 = 0. VR: the pull is
// Weapon_PullTriggerByHand (the original's requests TriggerDetonator, an
// animation the hand replaces). Not called: thunk_FUN_02569090 (role
// unknown, explosives.md OPEN).
//
// Calls (original): Inventory_SpawnHeldProjectile, Relation_Set (the
// re-link), ComponentStore_Find, Inventory_EquipTemporaryWeapon,
// Weapon_FireShot, Weapon_ReleaseTrigger; ours: Weapon_PullTriggerByHand.
// Writes: RuntimeInventory +0x20; RuntimeWeapon +0x2c; the projectile's
// physical link.
#pragma once

#include <cstdint>

namespace mc2vr::reimpl {

uint32_t Human_CreateExplosiveProp(uint32_t human, uint32_t palm);
void Human_EnterThrowState(uint32_t human, uint32_t weapon);
bool Player_DetonateTrigger(uint32_t human, uint32_t weapon);

} // namespace mc2vr::reimpl
