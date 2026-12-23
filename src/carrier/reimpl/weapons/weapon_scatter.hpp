// Weapon_UpdateScatter (0x0051a700) — reimplementation.
//
// STATUS: transcribed (2026-12-23) from the disassembly; not live-verified yet.
// Ghidra plate: Weapon_UpdateScatter. Notes: docs/reverse_engineering/weapon_fire.md
// ("Reload, aim mode, scatter"), docs/weapons.md ("Scatter").
// Original: EDI = weapon component, stack (dt, trigger held, owner, player);
// the caller pops. Its only caller is Weapon_UpdateFire, reimplemented, which
// calls ours directly: no entry.
//
// Per weapon per frame, before the shot gate: with a refire period above
// 1e-4 the current scatter (weapon component +0x48) recovers by
// ScatterPerShot / refire period x (0.5 trigger held, else 2) x dt; then it
// is clamped to ScatterMin..ScatterMax, or to ScatterAimModeMin..Max when the
// weapon is player-controlled and the owner's human state has the aim-mode
// bit (+0x3e bit 0, LT's aim). Weapon_ApplyScatter adds ScatterPerShot per
// bullet and shoots inside a cone of that half-angle.
//
// VR (weapons::scatter_range, the owner holds the weapon in a tracked hand):
// no aim mode; the front grip selects the range (held with both hands, or a
// gun without a grip: the tighter of the two per bound; one hand on a gun
// with a grip: the normal range).
//
// Calls (original): ComponentStore_Find (also through the getter 0x0052f380,
// the same cached lookup, SecuROM-mutated plaintext 0x00632b30).
// Writes: weapon component +0x48 and its WeaponScatter cache (+0x18, +0x1c).
#pragma once

#include <cstdint>

namespace mc2vr::reimpl {

// vr: the owner holds this weapon in a tracked hand (weapons::barrel_aim);
// weapon: its handle (ours, for the VR rule; the original doesn't take it).
void Weapon_UpdateScatter(uint8_t *wcomp, float dt, bool trigger, uint32_t owner, bool player, bool vr,
                          uint32_t weapon);

} // namespace mc2vr::reimpl
