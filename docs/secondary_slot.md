# The secondary slot: the explosives (live-verified 2026-12-26; tuning OPEN)

A [body slot](body_slots.md) for the VR player's secondaries (grenade, C4, the C4 detonator). The selected one, if available, hangs on the slot, where the tracked hands grab, cycle, throw and fire it. It's built the way the engine holsters guns: a hardpoint on the player models plus an `EquipmentDock` row on each item's template. It uses the engine's own selection, trigger and throw paths. What all body slots share (the grab, the use-button claim, the by-hand throw, the aim dots) is in [body_slots.md](body_slots.md); this note covers the secondaries' rules. Engine side: [reverse_engineering/explosives.md](reverse_engineering/explosives.md), [reverse_engineering/hardpoints.md](reverse_engineering/hardpoints.md), [reverse_engineering/tdb_format.md](reverse_engineering/tdb_format.md).

## Assets

- The hardpoint `HP_VR_Secondary` of `assets/rigs/player_gear.toml` ([body_slots.md](body_slots.md#the-slot)): under `Bone_Hips`, at the front left of the belt.
- `assets/templates/Grenade.toml`, `C4.toml`, `C4 Detonator.toml` (`kind = "template"`, overrides): one `EquipmentDock` row each (`[[EquipmentDock]]`: the stock templates have none), RemoteHardpoint `HP_VR_Secondary`, priority 1, no stow/equip actions (the attach is instant).
- **One shared hardpoint** works because only one secondary is ever docked (the dock rule below): a dock is free only while no physical link child of the human uses it as parent (`Inventory_FindFreeHolsterSlot`), and the old selection always leaves it before the new one takes it.
- All need game data (`-DMC2VR_GAME_DATA`). `mc2vr_packager resolve "C4 Detonator" --game-data <GAME_DIR>/data` shows a resolved template.

## Engine side (`reimpl/weapons/inventory_secondary.hpp`)

- **Availability, one predicate** (`Secondary_Available(human, weapon)`), from the engine's state, used by everything (the offer, the cycle skip, the dock, the upkeep):
  - thrown (grenade, C4): `Weapon_CanFire`'s own ammo test (`inventory::thrown_has_ammo`: reserve, an infinite template, the owner in InfiniteAmmo; and an owner);
  - trigger (the detonator): something to set off (`Secondary_TriggerTargets` > 0): rows of `g_Rel_ProjectileOwner` under the item's own TriggerName (its `WeaponTrigger` row) thrown by the player, or any thrower's with bBroadcast: the rows `TriggerEvent_Dispatch` would fire. The detonator's TriggerName is the key every thrown projectile gets, so a grenade in flight or a placed mine also keeps it available: it would set those off too (stock-true, [reverse_engineering/explosives.md](reverse_engineering/explosives.md#c4)). In the stock game it appears only after a C4 throw; no stock path removes it, this is the VR slot's rule. A future trigger item (the satellite designator, mines) needs no special case.
  - The stock game has no such rule (its cycle and selection take empty explosives, [explosives.md](reverse_engineering/explosives.md#selection-and-the-cycle-static-2026-12-26)).
- **The dock rule** (`Secondary_Docks`): a secondary takes its `EquipmentDock` only while it's the selected one (inv `+4`) and available; every other one gets the stock no-slot state (parent 0, hidden, link `+4` = 0). Applied inside the placements (`Inventory_AttachToHardpoint`'s holster branch, `Inventory_AttachToHolster`), so the give, the loadout, a load's re-attach and the deferred attach all follow it.
- **Re-placed at the engine's transitions** (`Inventory_PlaceSecondary`: the holster placement by the rule; a docked one gets the current visibility mode's state, since `Inventory_SetWeaponVisibility` only runs on state-change events):
  - `Inventory_SwitchSecondary` (reimplemented, entered from all its callers: the D-pad, the loadout, Lua, net): the old selection leaves the dock, then the new one takes it if available.
  - `Inventory_EquipWeapon` of a secondary (the pickup commit, a load's re-equip of the selected link, `Inventory_EquipTemporaryWeapon`'s detonator after a C4 throw): the replaced secondary leaves, the new one takes the dock if available, instead of the stock parent-0 attach.
  - Its availability changing (the provider's upkeep, below).
- **Visibility is the stock rule**: a docked type-1 link shows on foot (modes 0 and 2) and hides in seats (mode 1); undocked links keep their hidden bit. No slot rule in the visibility pass, no per-frame enforcement.
- So **"docked" = "selected and available"**; with nothing available nothing is docked.

## Interaction (`vr/secondary_slot`, engine reads and calls `vr/secondary_slot_engine` and `vr/body_slot`)

The provider `secondary`.
- **Offered:** the docked secondary on its dock, at its world pose ([the slot's interactable](body_slots.md#the-slot)), with a "Grab <name>" prompt; not while a hand holds it (its projectile cooking, the item back on the dock).
- **Holds:** the [hand record](weapons.md#the-hand-record)'s secondaries (`weapons::held`, source secondary). It **cooks** while the held item is the busy weapon with a projectile spawned (inv `+0x1c`): the projectile is that hand's.
- **Grab:** the item's `RuntimePhysicalLink` re-parented to the hand's palm (identity local) and the record written (`weapons::take_in_hand`). Link `+4` stays the dock, so any engine re-placement puts it back in the slot.
- **Release (grip):** `hand_use::release` ([body_slots.md](body_slots.md#use)): the record cleared, an unused item re-placed by the dock rule: back in the slot while available. An unavailable one (e.g. a detonator with nothing left to set off) leaves the slot and the upkeep cycles on. A live projectile is dropped ([body_slots.md](body_slots.md#the-by-hand-throw-body_slotthrower)). The same happens when the provider stops taking part (hands inactive, a seat).

### Use

The hand's trigger on what it holds.
- **Thrown item:** the body slots' by-hand throw ([body_slots.md](body_slots.md#the-by-hand-throw-body_slotthrower)). After the pull the item is re-placed: it stays in the slot while it has ammo, and the last one leaves it; the hand record still names the hand until the throw (or drop) lets go. Cooking is stock (the grenade's fuse: 3 s). On the release, `Human_EnterThrowState` clears `+0x2c` and equips a TriggerTemplate: C4 → the detonator, selected and docked by the equip.
- **Detonator (press):** `Weapon_CanFire`, then `Player_DetonateTrigger`. This is `Player_DetonateWhileAirborne`'s instant sequence: the by-hand pull, `Weapon_FireShot`'s trigger branch, then `Weapon_ReleaseTrigger(det, −1)`, which sets link flag 8, and inv `+0x20` = 0. The by-hand pull skips the `TriggerDetonator` request. Next frame every target explodes.
- **After a throw the hand is empty**: the throw lets go of the record (the item stayed in the slot at the pull). The next one is taken from the slot.

### The selection upkeep

One rule in the provider's update instead of per-case branches: on a change of (the selection, its availability, the set of available secondaries), once no hand holds the selection:
- available → placed (docked if it isn't);
- unavailable → once nothing is busy (no busy weapon, no projectile in hand, not locked: waits for the throw, a reload, a script, so the stock switch isn't refused) the slot's cycle; landing on nothing available, nothing is docked and the latch holds until an availability changes (a pickup, a C4 thrown).

What it covers: the last grenade thrown (cycles on after the release), a C4 throw (the engine selects the detonator: available, docked), the detonator after its targets are gone (detonated, blown up by something else; held: after the let-go) is switched away (the stock switch destroys a fired one, flag 8; a never-fired one is kept and skipped), a fuse going off in the hand, a drop while the hands were inactive, pickups.

### Cycle: the holding hand's use button

- The slot's claim ([body_slots.md](body_slots.md#cycle-the-holding-hands-use-button)): for the hand holding a secondary.
- A taken press: the slot's cycle, `Inventory_SwitchSecondary(human, 0)` (the D-pad's stock cycle: the inv `+4` / `+0x10` / `+0x14` rotation, the detonator in turn), repeated (at most once per owned secondary) until the selection is available: our addition, the stock cycle doesn't skip. The hand holding the old selection takes the new one. Refused while a projectile is in a hand.

### Prompts

The held item has no release preview; its label is its name tag, "[name]" ([interaction_prompts.md](interaction_prompts.md#what-a-prompt-says)).

The aim indicator is the body slots' ([body_slots.md](body_slots.md#the-by-hand-throw-body_slotthrower)).

## Logs

- **The state line**, one on every change of the selection, its availability or dock, what the hands hold, or the owned set: `secondary: selection <sel> (name, class, reserve, targets T) available | NOT available, docked on <dock> (shown|hidden) | not docked … | hands L <item> (live) R … | inv +4/+0x10/+0x14 … | owned [<w> (unavailable) (docked), …]`. `targets` is the detonator's live target count (−1 for others). The audit invariant: docked ⇔ selected and available, at most one `(docked)` in the owned list.
- Placements: `secondary: <item> placed (<why>): docked on <dock> | not docked (no slot) | destroyed, link parent …, shown|hidden`; first dock per item: `secondary: <item> … on dock <hash> …: hardpoint resolves | DOESN'T resolve … m from it`.
- Upkeep: `secondary: upkeep: the selection <sel> (class, reserve, targets) isn't available: cycling`, then the cycle line.
- Cycle: `secondary: cycle (use | the selection isn't available): A -> B (name, class, reserve, available | NOT available: nothing is) in N switch(es) of M secondaries | inv … -> …`; `secondary: cycle (…) refused by Inventory_SwitchSecondary …`; `interaction: use press -> taken by secondary cycle …`.
- Grab / use: `secondary: <hand> hand took …`; the throw lines ([body_slots.md](body_slots.md#logs)), then `secondary: <weapon> reserve now N` after a pull and `secondary: after the throw: rw +0x20 …, selected …, reserve N`; `secondary: <hand> hand fired detonator D at T target(s): …`.
- Windows: `controls: … use presses …`, and the body slots' ([body_slots.md](body_slots.md#logs)).

## Live

- 2026-12-26 (before the redesign): the patched `world` loads, the hardpoint follows the hips, grabbing / releasing feel right; cycling, throws (grenades 12.9–14.1 m/s, C4 6.5 m/s), cooking, dropping a live grenade, the aim dots, the stock use away from the belt (blocked while a grenade is held) work; a C4 throw selected the detonator. Seen then: grenade and C4 shown overlapping (the visibility pass doesn't run per frame), and a spent detonator returned to the slot: both the reason for this redesign.
- Redesign (2026-12-26, the user's run): behaves as intended, no pain points: one item on the belt (36 state lines, never more than one `(docked)`); cycling as expected; C4 sticks, several can be deployed, the detonator sets them off; the detonator's `targets` count fell 1 → 0 after its C4 went off (the projectile-owner rows go away with their projectiles).

## OPEN

- One hardpoint serves all items, so a per-item offset would go on the item side (the slot's place: [body_slots.md](body_slots.md#open)).
- Two hands: a gun's trigger held in the other hand refuses the pull (the by-hand throw needs inv `+0x20`, the original's rule); a cooking projectile no longer blocks the other hand's gun (the per-hand busy rule takes any item a VR hand holds, [weapons.md](weapons.md#the-hand-record)): live check; fire disabled by the game while cooking (binoculars) throws it (the release edge).
- The proximity mine: its own dock row (the hardpoint is shared).
