# Belt items (OPEN: first pass live-verified 2026-12-26)

The VR player's secondaries (grenades now; C4 and others later) hang visibly on the body and are grabbed from there with a tracked hand. Built the way the engine holsters guns: a hardpoint record on the player models plus an `EquipmentDock` row on the item's template, so the stock placement puts it there. Engine side: [reverse_engineering/explosives.md](reverse_engineering/explosives.md), [reverse_engineering/hardpoints.md](reverse_engineering/hardpoints.md), [reverse_engineering/tdb_format.md](reverse_engineering/tdb_format.md). Not the VR gun slots ([weapons.md](weapons.md)), which hide stowed guns.

## Assets

- `assets/rigs/player_gear.toml` (`kind = "model_fragment"`, [mod_assets.md](mod_assets.md#inheritance)), included by all 16 player model files (`include = ["rigs/player_gear"]`): record `HP_BeltGrenade` (`5AFB3473`) under `Bone_Hips`, offset (0.13, −0.02, 0.12) m in model axes (front left of the belt; model rest (0.13, 1.045, 0.095)). A first guess: tune it in the file.
- `assets/templates/Grenade.toml` (`kind = "template"`, an override of the stock `Grenade`, [mod_assets.md](mod_assets.md#template)): one new `EquipmentDock` row, `[EquipmentDock.belt]`, on `Grenade` (`80002331`), RemoteHardpoint `HP_BeltGrenade`, LocalHardpoint 0 (the item's origin on the record), priority 1, no stow/equip actions (the attach is instant).
- Both need game data (`-DMC2VR_GAME_DATA`): the overridden player models and the patched `world` are built client-side. `mc2vr_assets resolve Grenade --game-data <GAME_DIR>/data` shows the resolved template.

## Engine side

- **Placement:** the stock give / loadout (`Inventory_AttachToHardpoint`, first free) and the re-holster paths put a docked secondary on its record; link `+4` = the dock. The visibility pass shows a Type-1 link with a dock on foot and hides it in seats.
- **Selection keeps it docked:** the reimplemented `Inventory_EquipWeapon` (`reimpl/weapons/inventory_draw.cpp`) re-places a secondary without a hand hardpoint through the holster placement instead of the stock parent-0 attach (which hid it). Covers a new explosive type's pickup and `EquipmentLink_OnLoaded`'s re-equip of the selected secondary on every wake. Without a dock: hidden, as stock.
- The stock LB throw is untouched: it spawns its own projectile into the left palm; the docked object stays.

## Interaction (`vr/belt`)

A provider of the interaction system ([interaction_providers.md](interaction_providers.md)), on foot only, after the weapons provider.
- **Offered:** each docked, shown secondary at its world pose, for a palm within 0.20 m; priority 15 (slot draw 20, ground gun 10); ring and "Grab <name>" prompt.
- **Grab:** the item's `RuntimePhysicalLink` is re-parented to the hand's palm (identity local); link `+4` stays the dock, so any engine re-placement puts it back on the belt. Holds are read from the link's parent each frame (anything else ends the hold).
- **Release:** back to the dock (`Inventory_AttachToHolster`, by `+4`). Also when the provider stops taking part (hands inactive, a seat).
- No use yet: no throw, no selection change.
- Logs: `belt: <item> on dock <hash> …: hardpoint resolves / DOESN'T resolve on the character at … | item at …, <d> m from it` (once per item and dock), `belt: secondary <item> has no dock …` (once), `belt: <hand> hand took …`, `belt: … back to its dock …`, `belt: … left the hand (engine)`.

## Live (2026-12-26)

- The patched `world` loads (the grenade gets its dock), the record follows the hips, the grenade shows on the belt; grabbing and releasing feel right.

## OPEN

- The record's place and orientation on the body (the grenade model's axes unknown: identity for now); a hand-relative grip pose for the held item.
- C4, the proximity mine: their own docks (records + rows).
- Use: the throw (the game's throw speed aimed by the hand, [reverse_engineering/explosives.md](reverse_engineering/explosives.md#the-throw-player-lb)); the trajectory preview (deferred).
