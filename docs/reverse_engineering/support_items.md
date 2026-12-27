# Support items: airstrike designators, PDA, binoculars

How the airstrike marker, the flares and the PDA exist in stock: enough to place VR versions. Static + from the TDB, 2026-12-26; plates: `LuaAirstrike_EquipDesignator`, `Inventory_EquipTemporaryWeapon`, `Template_IsDesignator`, `Weapon_FireShot_Body`. Explosives: [explosives.md](explosives.md). Player modes: [player_modes.md](player_modes.md).

## Designators are temporary primaries

- Five templates, all **Equipment TYPE 0** with `EquipmentDock` rows (`Template_IsDesignator` lists them):
  - thrown (WeaponThrown, class 1): **Smoke Designator** `800052F2` (projectile Smoke Grenade Projectile `80007D95`, model `FA394A93`), **Beacon Designator** `800063E7` (`ammo_designator_beacon` `800063E5`, `Sticky`), Satellite Designator `800052F3`;
  - fired (WeaponProjectileBase): **Flare Designator** `80007CCC` (a flare gun: Flare Projectile `80007CCB`, `RedEffectComponent` trail, ObjectScript), **Laser Designator** `80007CCE` (SpecialCaseType 3, clip 999).
  - Their projectiles carry ObjectScript `3382324702`: presumably the script that calls the strike in.
  - "Flares" in the game are this flare gun; there is no throwable flare item (the `Flare*` templates are vehicle countermeasure effects).
- **Flow:** the PDA menu (script) picks a strike; Lua `Airstrike.EquipDesignator(human, template, …)` → `Inventory_EquipTemporaryWeapon` (spawn, link flag 2, equip in hand, inv `+0`). It's used like a gun (RT); the thrown ones release through the thrown branch, which then removes the temporary weapon (`Inventory_RemoveTemporaryWeapon(1)`, a primary is drawn again). `LuaAirstrike_RemoveDesignator` cancels.
- Their docks don't fit the player: RemoteHardpoint `38469E35` (smoke, beacon) is on no model, `BF4AAD1B` (flare, laser) is an NPC hip hardpoint; and a temporary link is destroyed on holster anyway ([weapon_attachment.md](weapon_attachment.md#hardpoints)). So stock never shows a stowed designator.

## PDA and binoculars

- **Modes, not items:** `Pda`, `PdaMenu` and `Binoculars` are PlayerModes ([player_modes.md](player_modes.md)) with their own GUI layouts (`mrxguipdalayout`, `mrxguisatellitelayout`, `mrxguibinocularslayout`) and cameras (`pda`, `binoculars`). The PDA is a HUD.
- **Yet the TDB has props for both:** `PDA` `80009AD9` (model `1C85BD73`, 15 × 10 × 2 cm) and `Binoculars` `80009AD8` (`E45965E8`), Equipment TYPE 0, EquipRemote = the left palm `FA761573`, no other component. No code constant or script number references them (byte scan of the exe; the doubles in every wad file): only the TDB and the `GuidMap`. Unused data, or reached by name from a script (OPEN).

## Consequences for VR

- A VR PDA has a stock template to start from (a left-hand prop with a model of the right size). It isn't an inventory item in stock; making it one (a Type-0 equipment) would put it in the primary rotation, so a player-gear link of its own fits better ([tdb_format.md](tdb_format.md#loading-static-2026-12-26)).
- Designators stay what they are: temporary primaries in the hand; a VR belt holds the Type-1 explosives only.

## OPEN

- Who references the `PDA` / `Binoculars` templates (scripts by name?), and the strike scripts (ObjectScript `3382324702`).
- What `FUN_00672eb0` resolves in `EquipDesignator` (a template by name or GUID).
