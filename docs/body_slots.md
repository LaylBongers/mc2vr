# Body slots: items worn on the VR body

A body slot is a hardpoint on the VR player's rig that shows one item. A tracked hand grabs the item there, uses it from the hand and lets go, and it returns to the slot. Two slots exist, each one interaction provider ([interaction_providers.md](interaction_providers.md)), on foot only, after the weapons provider:
- the **secondary slot** ([secondary_slot.md](secondary_slot.md)): the selected explosive (grenade, C4, the C4 detonator), on `HP_VR_Secondary`;
- the **support slot** ([support_slot.md](support_slot.md)): the selected support's designator (smoke, beacon, flare gun, laser, satellite), on `HP_VR_Support`.

The VR gun slots over the shoulders are different: they hold guns, hidden, reached by body zones ([weapons.md](weapons.md)). What the body slots share is below. The code is `vr/body_slot.{hpp,cpp}` (links, the slot's interactable, the by-hand throw) and `vr/hand_use.{hpp,cpp}` (what a hand does with what it holds); each provider keeps its slot-specific rules.

## The slot

- **A hardpoint on the rig:** `assets/rigs/player_gear.toml` (a model_fragment included by all 16 player model files, [mod_assets.md](mod_assets.md#inheritance)) adds the hardpoints under `Bone_Hips`: `HP_VR_Secondary` at the front left of the belt, `HP_VR_Support` mirrored at the front right. Both are first guesses; they can be moved in the editor.
- **The shown item:** one per slot, with two sources.
  - The secondary is an engine object docked there. Its template's `EquipmentDock` row names the hardpoint, and the stock visibility shows it.
  - A designator doesn't exist before activation. The support slot shows a display prop instead: a single generic `MC2VR Slot Display` template whose model is set from the designator template's stock `ModelName`, linked to the hardpoint.
- **The interactable** (`body_slot::slot_item`): the slot's point, for a palm within 0.20 m, priority 15 (between a gun slot draw, 20, and a ground gun, 10), with a ring and a prompt.
- **Holds are the hand record's:** a hand holds the item its [hand record](weapons.md#the-hand-record) names (`weapons::held`), with the item's projectile while it cooks; each slot takes its own source (secondary, support). The record is written when the hand takes the item (the secondary slot's grab and cycle, the reimplemented equip for the designator) and cleared when it lets go. The item's physical link to the palm (`body_slot::link_to`) is presentation, not the hold.
- **Hold identity:** the core disarms a hand's fire when its hold changes ([interaction_input.md](interaction_input.md)). The hold is the item itself: the secondary (a cycle is a new item, so a new press), the designator; the support slot's display while no designator is out (its entry). Grabbing is the grip, not the trigger, so nothing carries a press across the display → designator change.
- **Release:** by the record's source (`hand_use::release`): a secondary goes back by the dock rule, a designator is removed (free) and the display returns. A live projectile in the hand is dropped (below). A gun's release is the weapons provider's (stow, ammo, drop).

## Cycle: the holding hand's use button

A hand holding a slot's item claims its own use button, the controller's primary button ([interaction_input.md](interaction_input.md#claimable-buttons); `body_slot::claim_use`, priority 10, no prompt). A taken press is the slot's cycle, and the next item replaces the held one in that hand: the secondary slot runs the stock secondary switch; the support slot cancels the designator and calls up the next entry of the published list (the stock menu isn't involved). A hand that only hovers at a slot claims nothing. The other hand's button stays the stock context action (entering a car, taking), and so does the holding hand's when it lets go.

## Use

The hand's trigger (`HandInput::fire`) on what it holds: one dispatch on the item's weapon class (`hand_use::use`), whichever slot it came from:
- **Thrown** (grenade, C4, the smoke and beacon designators): the by-hand throw below.
- **Gun** (the flare and laser designators): the per-hand trigger module the VR guns use (`weapons::hand_trigger`: the stock RT block per hand, [weapons.md](weapons.md)). The reimplemented `Weapon_UpdateFire` fires along the barrel of a gun in a tracked hand (`weapons::barrel_aim`).
- **Trigger:** a secondary detonates (`Player_DetonateTrigger`, [secondary_slot.md](secondary_slot.md#use)). The satellite designator does nothing yet ([support_slot.md](support_slot.md)).

The dispatch reports what happened (pulled, thrown, fired, detonated); the slot does its own follow-up (the secondary returns to its dock while its projectile cooks; the support slot hides the thrown designator weapon instance so it does not overlap the projectile in the palm).

### The by-hand throw (`body_slot::Thrower`)

It uses the **by-hand trigger entries** (`Weapon_PullTriggerByHand` / `Weapon_ReleaseTriggerByHand`, [reimpl.md](reimpl.md)). Engine callers of the pull and release keep the original behaviour. The hand's calls skip the action-state requests (`GrabGrenade`) and the throw animation, because the hand is the animation. The steps the animations would run are named helpers (`reimpl/weapons/throwable_events.hpp`). The design: the game's throw speed, aimed by the hand, no momentum.
- **Pull (press):** `Weapon_CanFire`, `Weapon_PullTriggerByHand`, `Human_CreateExplosiveProp` (the `createexplosiveprop` event's work, `Inventory_SpawnHeldProjectile`: reserve −1, the projectile, inv `+0x1c`), re-linked to this hand's palm. Cooking is stock: the fuse runs from the spawn.
- **Throw (release):** the hand's aim is out of the palm, as at the start of a throw. OpenXR grip +X is the palm normal, pointing away from the left palm and into the right one, so the aim is left +X, right −X, turned into the world (`Frame::stage_to_world`). `Player_ComputeThrowVelocity` runs with that aim instead of the camera's (pitch + ThrowAngle, the speed from the pitch/velocity pairs). Then `Weapon_SetAimDir` and `Weapon_ReleaseTriggerByHand(w, speed)`: released at once. That is `Weapon_FireShot`'s thrown branch (the `releasegrenade` event's work: launched from the hand's pose, the stock release-point fix-up, velocity = speed · dir, spin), then `Human_EnterThrowState`.
- **Drop:** a live projectile let go of (grip released, the provider stopping): `Weapon_ReleaseTriggerByHand(w, −1)`, the engine's drop (speed < 0: 1 m/s down).
- **Aim indicator:** while a hand holds a thrown item (and while its projectile cooks), the provider publishes its release as an `interaction::Aim`: the origin is the item's or the projectile's pose, the velocity is the game's throw for the hand's aim. The core lays `kAimDots` (8) dots 0.3 m apart along the direction, drawn by `vr/grab_rings` ([grab_rings.md](grab_rings.md)). A trajectory preview would replace `aim_points` only (the arc needs the gravity: [explosives.md](reverse_engineering/explosives.md) "Preview inputs"). The indicator ignores the release-point fix-up.

## Logs

The prefix is the slot's (`secondary:`, `support:`). The shared lines:
- `<slot>: <hand> hand pulled <weapon>: projectile P in the <hand> palm (link parent …), fuse running`;
- `<slot>: <hand> hand's trigger on <weapon>: no throw (<why>; reserve N)`;
- `<slot>: <hand> hand threw <weapon>'s projectile P after F frames: hand dir … -> dir … at S m/s (aim grip ±X …, player +0 = …) from … | after: inv +0x1c …`;
- `<slot>: <hand> hand dropped <weapon>'s live projectile P (<why>)`.

Slot-specific lines are in each slot's note. Window lines: `interaction: use claimed frames= | presses taken= …` (frames summed over the hands); a press logs `interaction: <hand> use press -> taken by <slot> …` or `-> no claim: the game's`, `grab_rings: … aim dots=…`.

## OPEN

- The hardpoints' places and orientations on the body; a hand-relative grip pose for a held item (the items' model axes are unknown: identity for now).
- The aim axis: a tuning tilt.
- The trajectory preview (deferred; the aim dots stand in).
