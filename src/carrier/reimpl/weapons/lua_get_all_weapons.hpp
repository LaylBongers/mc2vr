// LuaHuman_GetAllWeapons (0x005bed50) — reimplementation.
//
// STATUS: transcribed (2026-12-22) from the disassembly; not live-verified yet.
// Ghidra plate: LuaHuman_GetAllWeapons. Notes:
// docs/reverse_engineering/savegame.md, docs/weapons.md#saves.
// Original: cdecl(L) -> int (Lua C function, Human.Inventory.GetAllWeapons(
// human [, bSkipTemporary])); returns one table of weapon handles.
// Entry: game::LuaHuman_GetAllWeapons (hooks/reimpl.cpp).
//
// Walks the human's RuntimeEquipmentLink records (RelationIter_Begin(rel,
// include_template 0, by_parent 1) / RelationIter_Next), skipping temporary
// links (flag 2) when argument 2 is true; each weapon with an Equipment goes
// to the primaries (Equipment +0 == 0) or the secondaries, the in-hand one
// (flag 1) noted. Pushes the in-hand primary first, the other primaries,
// then the secondaries likewise (light userdata), packs them into a table
// and returns the iterator's pool node. The save script's only read of the
// player's weapons: list position 1 is what the load puts in hand.
//
// VR (weapons::on_list_primaries, between the walk and the pushes): for the
// VR player the primaries are listed in VR slot order, so the load's
// loadout (p1, then p2: slot 1, then slot 2) puts each gun back on its
// shoulder. A held VR slot gun is listed in the first free slot (as a stow
// would place it), or not at all with both slots full (lost, like a drop).
// Live state is untouched.
//
// Deviations: a record lookup past the relation's count skips the record
// (the original dereferences null); more than 12 weapons stop being listed
// (the original's unbounded slot search runs into its iterator).
//
// Calls (original): LuaArg_GetHandle, LuaArg_GetBool, lua_checkstack,
// RelationIter_Begin, RelationIter_Next, ComponentStore_Find (Equipment),
// luaD_reallocstack, LuaStack_PackIntoTable; RelationIter_End inlined.
// Debug tap: weapon_census::on_get_all_weapons.
#pragma once

namespace mc2vr::reimpl {

int LuaHuman_GetAllWeapons(void *lua);

} // namespace mc2vr::reimpl
