// Weapon_CanFire (0x0051e2d0), Weapon_PullTrigger (thunk 0x0051df70 ->
// native 0x024e6a10) and Weapon_ReleaseTrigger (0x0051e0e0) —
// reimplementation: a weapon's trigger and the owner's busy weapon
// (RuntimeInventory +0x20).
//
// STATUS: transcribed (2026-12-22) from the disassembly (the pull from the
// relocated native code, tools/securom_trace.py). Live (2026-12-22): two
// hands, NPC weapons, emplaced and vehicle guns; (2026-12-26) the by-hand
// thrown pull / release (the body slots' grenades, C4 and designators, docs/body_slots.md).
// Ghidra plates: Weapon_PullTrigger, Weapon_ReleaseTrigger. Notes:
// docs/reverse_engineering/weapon_fire.md ("One busy weapon per inventory"),
// docs/weapons.md ("Two hands").
//
// Weapon_CanFire: cdecl(weapon) -> AL. Callers: the controller's RT / LB
// blocks, AI, the VR trigger module. Entry: game::Weapon_CanFire. A weapon
// with a linked sub-weapon (the record of the store its inline gate 0x004e0ffa
// loads from the runtime slot 0x024db1dc, +4 != +8) answers for the
// sub-weapon (PoseStore_HandleToSlot's handle table, FUN_004d54b0 on the physical
// links). Guns: clip > 0, refire timer run out, not +0x32 & 0x20; thrown:
// reserve, an infinite template (store 0x017bb9a8 +4 == -1) or the owner in
// InfiniteAmmo, and an owner (inventory::thrown_has_ammo); trigger: an owner. Then the owner's inventory:
// not locked or switching (flags 8, 4), and no OTHER weapon busy (inv +0x20).
// VR: the other hand's busy gun doesn't count (weapons::other_hand_busy).
//
// Weapon_PullTrigger: cdecl(weapon, bAlt) -> AL. Its plaintext address is a
// `jmp [slot]` thunk (never hooked), so ours has no entry: the VR trigger
// module (vr/weapons.cpp) calls it for the VR player's guns; every other
// caller (the controller's RT / LB blocks, Weapon_ExecuteCommand, AI,
// scripts: 12 plaintext call sites and one in .securom) keeps the original.
// Ours transcribes the gun path (WeaponClass::kGun); thrown and trigger
// weapons are passed to the original (the by-hand pull below transcribes
// theirs). Refuses while the weapon's trigger is held, the
// owner's inventory is busy (inv +0x20 set) or switching / locked (flags 4,
// 8; flag 0x10 posts event 0x1958ad94); a gun with release-after-shot
// pending (+0x32 & 8) refuses; sets +0x32 |= 4 (at least one shot), clears
// the needs-reload bit 0x10 unless the weapon component's +0x50 & 0x40 (the
// original reads that store through the VM gate 0x01aa0200; the same field
// and bit Weapon_Reload reads from the weapon component store 0x017bdc58),
// sets the trigger bit +0x26 |= 0x10, inv +0x20 = weapon, event 0x3a0ab2ef.
//
// Weapon_ReleaseTrigger: cdecl(weapon, a, b) -> AL. ~60 plaintext callers.
// Entry: game::Weapon_ReleaseTrigger. Refuses unless inv +0x20 is the weapon
// and the inventory isn't locked. Guns: release-after-shot pending refuses;
// a minimum shot pending (+0x32 & 4, or a player gun waiting for aim and not
// reloading) sets +0x32 |= 8 instead (a mounted gun clears inv +0x20 first);
// otherwise inv +0x20 = 0 unless reloading, the owner's animation message
// 0x169d67c0 when the refire timer has run out, weapon component +0x52 = 0,
// +0x32 &= ~2. Thrown: +0x28 = a, Weapon_BeginThrowAnim(owner, rw, b) when armed,
// inv +0x20 = 0 unless held. Placed: link flag 4 -> link flag 8. Then
// (trigger held) event 0x603e7b14, +0x26 &= ~0x10, +0x20 = 0.
//
// VR (two hands; weapons::other_hand_busy, weapons::on_busy_released): the
// VR player's in-hand guns each have their own trigger (+0x26 bit 0x10) and
// inv +0x20 means "a busy in-hand gun, if any":
//   - the pull isn't refused because the OTHER hand's gun is the busy one,
//     and then leaves inv +0x20 as it is (it's set only when empty);
//   - the release of an in-hand gun that isn't inv +0x20 proceeds without
//     touching inv +0x20; releasing the busy gun hands inv +0x20 over to the
//     other in-hand gun if its trigger is still held or it's reloading.
// Every other human: the original's behaviour (one gun in hand).
//
// Weapon_PullTriggerByHand / Weapon_ReleaseTriggerByHand: the trigger of a
// tracked hand (the VR body slots, docs/body_slots.md), separate entries so
// every engine caller of the pull / release keeps the original's behaviour:
//   - the pull of a thrown / trigger weapon transcribes the original's branch
//     (native 0x024e6a10: refused while the throw animation plays, rw +0x2c
//     & 1, or without an owner; trigger bit, inv +0x20, event 0x3a0ab2ef)
//     without its action-state request (GrabGrenade / TriggerDetonator): the
//     hand is the animation. Refused while another weapon is busy (the
//     original's rule; the two-hand exemption is for guns). A gun by hand is
//     the gun path.
//   - the release of a thrown weapon with its projectile spawned (rw +0x2c &
//     2) skips Weapon_BeginThrowAnim and releases at once, after the trigger
//     bookkeeping (the stock order): Weapon_FireShot's thrown branch (the
//     releasegrenade event's work: launch inv +0x1c from the hand at rw +0xc
//     · speed; speed < 0 drops it), then Human_EnterThrowState
//     (throwable_events.hpp: rw +0x2c cleared, a TriggerTemplate equipped:
//     the C4 detonator).
//
// Calls (original): ComponentStore_Find, EventQueue16_Post, EventQueue12_Post,
// Relation_FindRecord, Weapon_BeginThrowAnim, the original Weapon_PullTrigger (thrown /
// trigger); by hand: Weapon_FireShot, Human_EnterThrowState. Writes: RuntimeWeapon +0x20, +0x26, +0x28 (thrown), +0x32;
// RuntimeInventory +0x20; weapon component +0x52; EquipmentLink +8 (trigger).
#pragma once

#include <cstdint>

namespace mc2vr::reimpl {

bool Weapon_CanFire(uint32_t weapon);
bool Weapon_PullTrigger(uint32_t weapon, uint32_t alt);
bool Weapon_ReleaseTrigger(uint32_t weapon, float a, uint32_t b);
// A tracked hand's trigger (above): no grab / throw / detonate animation.
bool Weapon_PullTriggerByHand(uint32_t weapon);
bool Weapon_ReleaseTriggerByHand(uint32_t weapon, float speed);

} // namespace mc2vr::reimpl
