# Savegame

What a save holds and how the player's weapons get into it and back. Static, plus one save file decoded, 2026-12-22. Plates: `SaveGame_*`, `LuaHuman_GetAllWeapons`, `LuaInventory_SetAllWeapons`, `FUN_005284d0`. Weapon model: [weapon_inventory.md](weapon_inventory.md).

## Format

- **A save is one Lua table, no world state.** `SaveGame_WriteSaveSingletonText` (`0x005a3c30`) calls the master script's (name at `0x01174b78`) `SaveSingleton` and writes the returned table as Lua source text (`{\n["key"] = value,\n…}`). `SaveGame_WriteSingleton` (`0x005a4240`) zlib-compresses it (`FUN_0075b1d0`) behind a 12-byte `htonl` header.
  - No object, component store or relation record is written. `RuntimeEquipmentLink` records (`+4`, flags, the padding with the VR slot record) never reach a save.
- **Where it goes:** the profile at `DAT_01175054 + 0x470` (limit 0x3000 bytes compressed; the `.profile` file under `My Games\Mercenaries 2\SaveGames`, blob at file `+0x468`), or for the name `"retry"` the in-memory checkpoint buffer `[DAT_00ed465c + 0x40398]` (size `+0x403a0`).
- **Load:** `SaveGame_Load` (`0x005a4510`, ← `LuaPg_LoadGame`, menu `FUN_006350d0`) decompresses (`FUN_0075b260`), prepends `"return "`, runs it and hands the table to the master script's `LoadSingleton`. `"retry"` reads the checkpoint buffer. Everything else is script work.

## Entry points

`SaveGame_Request(name)` (`0x005a4040`) ← `LuaPg_SaveGame` (Lua `Pg.SaveGame`: the scripts' autosaves and checkpoints) and the menu save `FUN_0060de10`. `"retry"` (checkpoint) first refreshes each player's `+0x148` position, then writes to the checkpoint buffer; any other name (`"autosave"`, a slot number) goes to the profile and the profile write (`thunk_FUN_0255ebb0`). **Checkpoints use the same table and writer as autosaves and manual saves.**

## The player's weapons in a save

- **Saved data** (decoded save, `tPlayerData[1].tEquipment`): a list of `{ template GUID, reserve }` pairs, e.g. `{ Sys.StringToGuid('0x8000436F'), 13 }`; 4 entries for 2 primaries + 2 secondaries. No clip, no object handle, no hardpoint, no "in hand" flag.
- **Read at save:** the only engine binding that lists a human's weapons is `LuaHuman_GetAllWeapons` (Lua `Human.Inventory.GetAllWeapons`): up to 6 primaries, **the one with link flag 1 (in hand) first**, then up to 6 secondaries (in-hand one first). The script maps each instance to its template (the GUIDs are templates) and reads the reserve. So "in hand" enters the save only as **list position 1**. (`LuaInventory_GetPrimaryWeapon` returns inv `+0`, else `+0xc`, else the first primary link.)
- **Restored at load:** the script's `Human.Inventory.SetAllWeapons` (`LuaInventory_SetAllWeapons`): DestroyAllWeapons, then `FUN_006f8ff0` (EAX = primary 1, ECX = primary 2, cdecl(human, secondary 1, secondary 2); negative handles = templates, spawned at the human with `Object_SpawnFromTemplate`) → loadout `FUN_005284d0`: `Inventory_GiveWeapon(p1, bInHand = 1)`, `Inventory_GiveWeapon(p2, 0)`, secondaries. **Only 2 primaries are used**; a third in the table is parsed into dead locals and dropped. The loadout refuses while the inventory is locked (`+0x2c & 8`, DisableWeapons), which fits the guns coming back at the HQ exit rather than at the load.
- **Which script calls** (and whether ammo is re-applied by list order or by template) is inferred, not read: the scripts are packed in the `.wad` files.
- `EquipmentLink_OnLoaded` isn't on the save path: links aren't saved, so what it re-attaches for the player at a load are links made after the spawn (the live census saw it run for the player once, at the load).

## Consequences for VR

- The stock loadout's in-hand give goes through the reimplemented placement (VR: `Inventory_SetPrimaryInstant` does nothing), so **every restored gun already comes out stowed**, slot 1 then slot 2 in list order ([../weapons.md](../weapons.md)). There is no saved in-hand state to clear.
- Stock, a held VR gun would be saved first (taking slot 1 after the load), with both slots full the list would have 3 primaries and the second slotted gun would be lost, and with an empty hand the order is the relation's, not the slots'. **Implemented (2026-12-22):** `LuaHuman_GetAllWeapons` is reimplemented (`reimpl/weapons/lua_get_all_weapons.cpp`) and lists the VR player's primaries in slot order, the held gun in its slot by the return rule (own slot if tagged and free, first free if untagged) or left out ([../weapons.md](../weapons.md#open), Saves).
- `SetAllWeapons`' argument parsing (Ghidra plate): positional `(human, p1, p2, s1, s2)` or one table walked by index from 1; each entry is resolved through `ComponentStore_Find(Equipment)` (no Equipment: skipped) and appended to the primaries (max 4) or secondaries (max 4). The lists are compacted, so the save can't carry an empty slot 1 (the gap case flips to slot 1).
- Census (`debug_weapon_census=on`): each `GetAllWeapons` (the human, the Lua caller's `chunk:line` via `luaL_where`, the walk and the returned handles) and `SetAllWeapons` (return address, Lua caller, arguments with a table's array part), bracketed by `SaveGame_WriteSaveSingletonText` and `SaveGame_Load` entries.

## OPEN

- The master script's save/load of `tEquipment` (which bindings, ammo matching) and when `SetAllWeapons` runs after a load or a checkpoint retry: the weapon census logs both bindings with their Lua callers; a save and a load (HQ and checkpoint retry) with it on settles it.
- Hibernation (`Object_OnRestored`) is a separate, in-memory mechanism; whether it keeps relation records raw wasn't traced (the player doesn't hibernate).
