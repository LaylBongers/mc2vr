# Belt items: the secondaries (OPEN: redesigned 2026-12-26, live test due)

The VR player's secondaries (grenade, C4, the C4 detonator) on the belt: the selected one, if available, hangs there; it's grabbed, cycled, thrown and fired with the tracked hands. Built the way the engine holsters guns (a hardpoint record on the player models plus an `EquipmentDock` row on each item's template) and on the engine's own selection, trigger and throw paths. Engine side: [reverse_engineering/explosives.md](reverse_engineering/explosives.md), [reverse_engineering/hardpoints.md](reverse_engineering/hardpoints.md), [reverse_engineering/tdb_format.md](reverse_engineering/tdb_format.md). Not the VR gun slots ([weapons.md](weapons.md)), which hide stowed guns.

## Assets

- `assets/rigs/player_gear.toml` (`kind = "model_fragment"`, [mod_assets.md](mod_assets.md#inheritance)), included by all 16 player model files: **one record, `HP_BeltSecondary`**, under `Bone_Hips`, offset (0.13, −0.02, 0.12) m in model axes (front left of the belt; a first guess).
- `assets/templates/Grenade.toml`, `C4.toml`, `C4 Detonator.toml` (`kind = "template"`, overrides): one `EquipmentDock` row each (`[[EquipmentDock]]`: the stock templates have none), RemoteHardpoint `HP_BeltSecondary`, priority 1, no stow/equip actions (the attach is instant).
- **One shared record** works because only one secondary is ever docked (the dock rule below): a dock is free only while no physical link child of the human uses it as parent (`Inventory_FindFreeHolsterSlot`), and the old selection always leaves it before the new one takes it.
- All need game data (`-DMC2VR_GAME_DATA`). `mc2vr_assets resolve "C4 Detonator" --game-data <GAME_DIR>/data` shows a resolved template.

## Engine side (`reimpl/weapons/inventory_secondary.hpp`)

- **Availability, one predicate** (`Secondary_Available(human, weapon)`), from the engine's state, used by everything (the offer, the cycle skip, the dock, the upkeep):
  - thrown (grenade, C4): `Weapon_CanFire`'s own ammo test (`inventory::thrown_has_ammo`: reserve, an infinite template, the owner in InfiniteAmmo; and an owner);
  - trigger (the detonator): something to set off (`Secondary_TriggerTargets` > 0): rows of `g_Rel_ProjectileOwner` under the item's own TriggerName (its `WeaponTrigger` row) thrown by the player, or any thrower's with bBroadcast: the rows `TriggerEvent_Dispatch` would fire. The detonator's TriggerName is the key every thrown projectile gets, so a grenade in flight or a placed mine also keeps it available: it would set those off too (stock-true, [reverse_engineering/explosives.md](reverse_engineering/explosives.md#c4)). In the stock game it appears only after a C4 throw; no stock path removes it, this is the VR belt's rule. A future trigger item (the satellite designator, mines) needs no special case.
  - The stock game has no such rule (its cycle and selection take empty explosives, [explosives.md](reverse_engineering/explosives.md#selection-and-the-cycle-static-2026-12-26)).
- **The dock rule** (`Secondary_Docks`): a secondary takes its `EquipmentDock` only while it's the selected one (inv `+4`) and available; every other one gets the stock no-slot state (parent 0, hidden, link `+4` = 0). Applied inside the placements (`Inventory_AttachToHardpoint`'s holster branch, `Inventory_AttachToHolster`), so the give, the loadout, a load's re-attach and the deferred attach all follow it.
- **Re-placed at the engine's transitions** (`Inventory_PlaceSecondary`: the holster placement by the rule; a docked one gets the current visibility mode's state, since `Inventory_SetWeaponVisibility` only runs on state-change events):
  - `Inventory_SwitchSecondary` (reimplemented, entered from all its callers: the D-pad, the loadout, Lua, net): the old selection leaves the dock, then the new one takes it if available.
  - `Inventory_EquipWeapon` of a secondary (the pickup commit, a load's re-equip of the selected link, `Inventory_EquipTemporaryWeapon`'s detonator after a C4 throw): the replaced secondary leaves, the new one takes the dock if available, instead of the stock parent-0 attach.
  - Its availability changing (the belt provider's upkeep, below).
- **Visibility is the stock rule**: a docked type-1 link shows on foot (modes 0 and 2) and hides in seats (mode 1); undocked links keep their hidden bit. No belt rule in the visibility pass, no per-frame enforcement.
- So **"docked" = "selected and available"**; with nothing available nothing is docked.

## Interaction (`vr/belt`, engine reads and calls `vr/belt_engine`)

A provider of the interaction system ([interaction_providers.md](interaction_providers.md)), on foot only, after the weapons provider.
- **Offered:** the docked secondary on its dock, at its world pose, for a palm within 0.20 m; priority 15 (slot draw 20, ground gun 10); ring and "Grab <name>" prompt.
- **Holds are derived from the engine each frame** (as the weapons provider's): a hand holds a secondary whose physical link parent is its palm; it **cooks** while the held projectile (inv `+0x1c`) is linked to its palm (the hold's item: the busy weapon). The provider keeps only the pull frame (cook time in the logs). Anything else (a load, a script, the fuse going off in the hand) ends the hold by itself.
- **Grab:** the item's `RuntimePhysicalLink` re-parented to the hand's palm (identity local); link `+4` stays the dock, so any engine re-placement puts it back on the belt.
- **Release (grip):** an unused item is re-placed by the dock rule (back on the belt while available; an unavailable one, e.g. a detonator with nothing left to set off, leaves the belt and the upkeep cycles on). A live projectile is dropped: `Weapon_ReleaseTriggerByHand(w, −1)`, the engine's drop (speed < 0 → 1 m/s down). Also when the provider stops taking part (hands inactive, a seat).

### Use

The hand's trigger (`HandInput::fire`) on what it holds, through **by-hand trigger entries** (`Weapon_PullTriggerByHand` / `Weapon_ReleaseTriggerByHand`, [reimpl.md](reimpl.md)): engine callers of the pull and release keep the original behaviour; the hand's skip the action-state requests (`GrabGrenade`, `TriggerDetonator`) and the throw animation, since the hand is the animation. The steps the animations would run are named helpers (`reimpl/weapons/throwable_events.hpp`). Design: the game's throw speed, aimed by the hand; no momentum.
- **Pull (press), thrown item:** `Weapon_CanFire`, `Weapon_PullTriggerByHand`, `Human_CreateExplosiveProp` (the `createexplosiveprop` event's work, `Inventory_SpawnHeldProjectile`: reserve −1, the projectile, inv `+0x1c`; re-linked to this hand's palm). The item is re-placed (still on the belt while it has ammo; the last one leaves it). **Cooking** is stock: the fuse (grenade 3 s) runs from the spawn.
- **Throw (release):** the hand's aim = out of the palm, as at the start of a throw (OpenXR grip +X is the palm normal, away from the left palm and into the right one: left +X, right −X), turned into the world (`Frame::stage_to_world`); `Player_ComputeThrowVelocity` with that aim instead of the camera's (pitch + ThrowAngle, the speed from the pitch/velocity pairs); `Weapon_SetAimDir`, `Weapon_ReleaseTriggerByHand(w, speed)`: released at once, `Weapon_FireShot`'s thrown branch (the `releasegrenade` event's work: launched from the hand's pose, the stock release-point fix-up, velocity speed · dir, spin), then `Human_EnterThrowState` (`+0x2c` cleared, a TriggerTemplate equipped: C4 → the detonator, selected, docked by the equip).
- **Detonator (press):** `Weapon_CanFire`, `Player_DetonateTrigger` (`Player_DetonateWhileAirborne`'s instant sequence: the by-hand pull, `Weapon_FireShot`'s trigger branch, `Weapon_ReleaseTrigger(det, −1)` which sets link flag 8, inv `+0x20` = 0). Next frame every target explodes.
- **After a throw the hand is empty** (the item stayed on the belt at the pull); the next one is taken from the belt.

### The selection upkeep

One rule in the provider's update instead of per-case branches: on a change of (the selection, its availability, the set of available secondaries), once no hand holds the selection:
- available → placed (docked if it isn't);
- unavailable → once nothing is busy (no busy weapon, no projectile in hand, not locked: waits for the throw, a reload, a script, so the stock switch isn't refused) the belt's cycle; landing on nothing available, nothing is docked and the latch holds until an availability changes (a pickup, a C4 thrown).

What it covers: the last grenade thrown (cycles on after the release), a C4 throw (the engine selects the detonator: available, docked), the detonator after its targets are gone (detonated, blown up by something else; held: after the let-go) is switched away (the stock switch destroys a fired one, flag 8; a never-fired one is kept and skipped), a fuse going off in the hand, a drop while the hands were inactive, pickups.

### Cycle: the use button

- The interaction core's claimable button ([interaction_input.md](interaction_input.md#claimable-buttons)): the belt **claims use while a hand holds a belt item or is within reach of the docked one** (priority 10; prompt "Use: next" beside the hand's prompt). Elsewhere use is the stock context action.
- A taken press: the belt's cycle, `Inventory_SwitchSecondary(human, 0)` (the D-pad's stock cycle: the inv `+4` / `+0x10` / `+0x14` rotation, the detonator in turn), repeated (at most once per owned secondary) until the selection is available: our addition, the stock cycle doesn't skip. A hand holding the old selection takes the new one. Refused while a projectile is in a hand.

### Prompts

The held item's prompt names its class's use verb (`use_verb`: thrown "throw", trigger "detonate"; a mine or designator would add its own); with the projectile in hand "Release trigger: throw".

### Aim indicator

- While a hand holds a thrown item (and while its projectile cooks), the provider publishes its release as an `interaction::Aim` (origin = the item's or projectile's pose, velocity = the game's throw for the hand's aim). The core lays `kAimDots` (8) dots 0.3 m apart along the direction (`aim_points`), drawn by `vr/grab_rings` ([grab_rings.md](grab_rings.md)).
- A trajectory preview replaces `aim_points` only (the arc needs the gravity: [explosives.md](reverse_engineering/explosives.md) "Preview inputs"). The indicator ignores the release-point fix-up.

## Logs

- **The state line**, one on every change of the selection, its availability or dock, what the hands hold, or the owned set: `belt: selection <sel> (name, class, reserve, targets T) available | NOT available, docked on <dock> (shown|hidden) | not docked … | hands L <item> (live) R … | inv +4/+0x10/+0x14 … | owned [<w> (unavailable) (docked), …]`. `targets` is the detonator's live target count (−1 for others). The audit invariant: docked ⇔ selected and available, at most one `(docked)` in the owned list.
- Placements: `belt: <item> placed (<why>): docked on <dock> | not docked (no slot) | destroyed, link parent …, shown|hidden`; first dock per item: `belt: <item> … on dock <hash> …: hardpoint resolves | DOESN'T resolve … m from it`.
- Upkeep: `belt: upkeep: the selection <sel> (class, reserve, targets) isn't available: cycling`, then the cycle line.
- Cycle: `belt: cycle (use | the selection isn't available): A -> B (name, class, reserve, available | NOT available: nothing is) in N switch(es) of M secondaries | inv … -> …`; `belt: cycle (…) refused by Inventory_SwitchSecondary …`; `interaction: use press -> taken by belt cycle …`.
- Grab / use: `belt: <hand> hand took …`; `belt: <hand> hand pulled <weapon>: projectile P …, reserve now N`; `belt: <hand> hand threw <weapon>'s projectile P after F frames: hand dir … -> dir … at S m/s (aim grip ±X …) from … | after: …`; `belt: <hand> hand's trigger on <weapon>: no throw (<why>)`; `belt: <hand> hand dropped …'s live projectile …`; `belt: <hand> hand fired detonator D at T target(s): …`.
- Windows: `interaction: use claimed frames= | presses taken= …`; `controls: … use presses …`; `grab_rings: … aim dots=…`.

## Live

- 2026-12-26 (before the redesign): the patched `world` loads, the record follows the hips, grabbing / releasing feel right; cycling, throws (grenades 12.9–14.1 m/s, C4 6.5 m/s), cooking, dropping a live grenade, the aim dots, the stock use away from the belt (blocked while a grenade is held) work; a C4 throw selected the detonator. Seen then: grenade and C4 shown overlapping (the visibility pass doesn't run per frame), and a spent detonator returned to the belt: both the reason for this redesign.

## OPEN

- **Live test of the redesign:** exactly one item on the belt (the state line's owned list: at most one `(docked)`); use at the belt cycles, skipping unavailable; the last grenade thrown cycles on; a C4 throw leaves the detonator docked; firing the detonator, then letting go, switches it away (destroyed); a detonator whose C4 was blown up by something else disappears (held: on letting go); a grenade in flight keeps the detonator available (expected). If the detonator never becomes unavailable after its C4 explodes, the projectile-owner rows outlive their projectiles (`targets` in the state line).
- Still due live: an actual detonation of a live C4; C4 sticking; throw distance/direction feel with the palm aim.
- The record's place and orientation on the body (the items' model axes unknown: identity for now; one record now serves all items, so a per-item offset would go on the item side); a hand-relative grip pose for the held item.
- The aim axis: a tuning tilt.
- Two hands: a gun's trigger held in the other hand refuses the pull (one busy weapon per inventory, the original's rule), and a cooking projectile blocks the other hand's gun; fire disabled by the game while cooking (binoculars) throws it (the release edge).
- The proximity mine: its own dock row (the record is shared).
- The trajectory preview (deferred; the aim dots stand in).
