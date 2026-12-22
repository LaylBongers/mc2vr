// LuaHuman_DisableWeapons (0x005be220) — reimplementation.
//
// STATUS: transcribed (2026-12-22) from the disassembly; not live-verified yet.
// Ghidra plate: LuaHuman_DisableWeapons. Notes:
// docs/reverse_engineering/weapon_inventory.md, docs/weapons.md.
// Original: cdecl(L) -> int (Lua C function, Human.DisableWeapons(human));
// three instructions: return LuaHuman_SetWeaponsEnabled(L, 0).
// Entry: game::LuaHuman_DisableWeapons (hooks/reimpl.cpp).
//
// The shared body (a SecuROM-mutated native routine behind a thunk) takes
// the gun out of the hand with the stock instant unequip, hides every weapon
// and locks the inventory: the HQ and scripted scenes.
//
// VR (weapons::on_scene_start, before the body): for the VR player, the gun
// in hand goes into a free VR slot (the normal stow), else it's dropped: no
// gun stays in hand (or hidden and unreachable) through the scene. The body
// then finds the hand empty.
//
// Calls (original): LuaHuman_SetWeaponsEnabled (thunk). VR: LuaArg_GetHandle
// (argument 1, as the body reads it).
#pragma once

namespace mc2vr::reimpl {

int LuaHuman_DisableWeapons(void *lua);

} // namespace mc2vr::reimpl
