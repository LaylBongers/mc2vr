// Inventory_SetWeaponVisibility (thunk 0x00529ce0 -> relocated native
// 0x02975000) — reimplementation: the weapons' per-frame visibility.
//
// STATUS: transcribed (2026-12-22) from the relocated native code
// (tools/securom_trace.py). Live (2026-12-22): two hands, NPC weapons,
// emplaced and vehicle guns. Ghidra plates:
// Inventory_SetWeaponVisibility, FUN_02975000. Notes:
// docs/reverse_engineering/weapon_inventory.md (Visibility per frame),
// docs/weapons.md ("Two hands").
//
// EAX = human, cdecl(mode), void. Its address is a `jmp [slot]` thunk whose
// target is relocated SecuROM code (never hooked), so ours is entered from
// its four plaintext call sites, each `call 0x00529ce0` redirected to our
// entry (hooks/reimpl.cpp, kCallSites): WeaponSystem_FrameUpdate 0x0051da70
// (per frame on foot: mode 1 when the state record's +0x20 is set, else 2),
// the human state change FUN_0051c280 0x0051c328, net FUN_006fc660 0x006fc686
// / 0x006fc6a8. LuaHuman_SetWeaponsEnabled's call (mode 1, in .securom)
// keeps the original.
//
// Locked inventory (flag 8): nothing. Otherwise per EquipmentLink record of
// the human (RelationIter, like LuaHuman_GetAllWeapons): visible = mode != 1,
// and in mode 2 not for an Equipment type 0 weapon that isn't in hand; a
// record with a hardpoint (+4 != 0) gets Weapon_SetVisible(visible); every
// weapon not visible gets Weapon_ResetOnHide (trigger released, a reload
// completed, refire reset, its busy status cleared). Then inv +0x28 = mode.
//
// "In hand" was inv +0 (the one primary in hand); it is now inv +0 or link
// flag 1 (in hand), so the VR player's second in-hand gun (two hands,
// docs/weapons.md) stays visible and keeps its trigger. For every other
// human the two agree (one in-hand primary).
//
// The secondary slot (docs/secondary_slot.md): no rule of their own. The stock rule shows a
// docked secondary (Equipment type 1, +4 != 0) in modes 0 and 2 and hides it
// in mode 1 (seats); the dock rule (Secondary_Docks,
// inventory_secondary.hpp) docks only the selected, available secondary, so
// the slot shows exactly that one. This pass runs only on the human's
// state-change events (live 2026-12-26: not every frame), so the placement
// that docks one applies the current mode itself (Inventory_PlaceSecondary).
//
// Calls (original): ComponentStore_Find, RelationIter_Begin / _Next (and the
// pool return), Weapon_SetVisible, Weapon_ResetOnHide. Writes:
// RuntimeInventory +0x28; the weapons' hidden bits and reset state.
#pragma once

#include <cstdint>

namespace mc2vr::reimpl {

void Inventory_SetWeaponVisibility(uint32_t human, uint32_t mode);

} // namespace mc2vr::reimpl
