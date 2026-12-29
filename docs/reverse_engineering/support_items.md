# Support items: airstrike designators, PDA, binoculars

How the airstrike marker, the flares and the PDA exist in stock: enough to place VR versions. Static + from the TDB, 2026-12-26; plates: `LuaAirstrike_EquipDesignator`, `Inventory_EquipTemporaryWeapon`, `Template_IsDesignator`, `Weapon_FireShot_Body`. Explosives: [explosives.md](explosives.md). Player modes: [player_modes.md](player_modes.md).

## Designators are temporary primaries

- Five templates, all **Equipment TYPE 0** with `EquipmentDock` rows (`Template_IsDesignator` lists them): thrown (WeaponThrown) **Smoke** `800052F2` and **Beacon** `800063E7`; guns **Flare** `80007CCC` (a flare gun) and **Laser** `80007CCE`; the **Satellite Designator** `800052F3` is a trigger item (WeaponTrigger). Per-type use, the call-in and the template table: [designators.md](designators.md).
  - "Flares" in the game are this flare gun; there is no throwable flare item (the `Flare*` templates are vehicle countermeasure effects).
- **Flow:** the support menu ([support_menu.md](support_menu.md)) fires an entry; its support module's designator calls `Airstrike.EquipDesignator(human, templateName, callback, args, bPull)` → `Inventory_EquipTemporaryWeapon` (spawn, link flag 2, equip in hand, inv `+0`). It's used like a gun (RT); the thrown ones release through the thrown branch, which then removes the temporary weapon (`Inventory_RemoveTemporaryWeapon(1)`, a primary is drawn again). `LuaAirstrike_RemoveDesignator` cancels.
- Their docks don't fit the player: RemoteHardpoint `38469E35` (smoke, beacon, satellite) is on no model, `BF4AAD1B` (flare, laser) is an NPC hip hardpoint; and a temporary link is destroyed on holster anyway ([weapon_attachment.md](weapon_attachment.md#hardpoints)). So stock never shows a stowed designator, and no designator object exists before a support is fired.

## PDA and binoculars

- **Modes, not items:** `Pda`, `PdaMenu` and `Binoculars` are PlayerModes ([player_modes.md](player_modes.md)) with their own GUI layouts (`mrxguipdalayout`, `mrxguisatellitelayout`, `mrxguibinocularslayout`) and cameras (`pda`, `binoculars`). The PDA is a HUD.
- **Yet the TDB has props for both:** `PDA` `80009AD9` (model `1C85BD73`, 15 × 10 × 2 cm) and `Binoculars` `80009AD8` (`E45965E8`), Equipment TYPE 0, EquipRemote = the left palm `FA761573`, no other component. No code constant or script number references them (byte scan of the exe; the doubles in every wad file): only the TDB and the `GuidMap`. Unused data, or reached by name from a script (OPEN).

## Consequences for VR

- A VR PDA has a stock template to start from (a left-hand prop with a model of the right size). It isn't an inventory item in stock; making it one (a Type-0 equipment) would put it in the primary rotation, so a player-gear link of its own fits better ([tdb_format.md](tdb_format.md#loading-static-2026-12-26)).
- Designators stay what they are: temporary primaries in the hand; the VR secondary slot holds the Type-1 explosives only. The supports are a list the menu widget holds ([support_menu.md](support_menu.md)), not an inventory. The VR support slot keeps its own selection over that list, shows the selected support's designator and puts it into the hand that triggers it: [../support_slot.md](../support_slot.md).

## OPEN

- Who references the `PDA` / `Binoculars` templates (scripts by name?). (The designator projectiles' ObjectScript `3382324702` = `C99A2DDE` is `MrxSupportManager`, and `EquipDesignator` takes the template by name: [designators.md](designators.md).)
