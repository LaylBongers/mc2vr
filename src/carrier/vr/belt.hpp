// VR belt items (docs/belt.md): the VR player's secondaries (grenade, C4,
// the C4 detonator) on the belt: the selected one, if available, docked on
// the belt; grabbed from there with a tracked hand, used from the hand,
// returned on release. A provider of the VR interaction system
// (vr/interaction.hpp). Update thread. The engine reads and calls:
// vr/belt_engine.{hpp,cpp}.
//
// The engine side (reimpl/weapons/inventory_secondary.hpp): one availability
// predicate (Secondary_Available: a thrown weapon with ammo, a trigger
// weapon with something to set off) and one dock rule (Secondary_Docks: only
// the selected, available secondary takes the one EquipmentDock record of
// the player models, assets/rigs/player_gear.toml); the engine's own
// selection transitions (the switch, the equip) re-place the secondaries by
// it, and the stock visibility shows what's docked.
//
// The provider:
//   - Upkeep (every frame): the selection is kept available. When the
//     (selection, availability) changes and no hand holds it: available ->
//     placed (docked); unavailable -> once nothing is busy, the belt's cycle
//     to the next available one (a fired detonator is destroyed by the stock
//     switch); nothing available -> nothing docked. So a throw of the last
//     grenade moves on, a C4 throw leaves the detonator (the engine selects
//     it) and the detonator goes when nothing is left to set off.
//   - Interactable: the docked secondary at its world pose, for a palm within
//     kReach; priority between the slot draw and the ground guns.
//   - Holds, derived from the engine each frame: a hand holds a secondary
//     whose physical link parent is its palm, and cooks the held projectile
//     (inv +0x1c) linked to its palm. Activate re-parents the item's link to
//     the palm (EquipmentLink +4 stays the dock: any engine re-placement
//     puts it back).
//   - Use (the hand's trigger): a thrown item is the game's throw: the press
//     pulls by hand and spawns the projectile into this hand (cooking from
//     now; the item is re-placed: on the belt while available); the release
//     throws it with the game's speed (Player_ComputeThrowVelocity) along the
//     hand's aim (out of the palm), at once (Weapon_ReleaseTriggerByHand). A
//     trigger item detonates (Player_DetonateTrigger).
//   - The use button (interaction Button::kUse): claimed while a hand holds a
//     belt item or is at the docked one; its press is the belt's cycle; a
//     hand holding the old selection takes the new one.
//   - The aim indicator: while a thrown item is held, its release (origin,
//     speed · direction) as interaction::Aim.
//   - Release (the grip): the item re-placed (back on the belt while
//     available); a live projectile is dropped (the engine's speed < 0
//     release). Also when the provider stops taking part (hands inactive, a
//     seat).
#pragma once

namespace mc2vr::interaction {
class Provider;
}

namespace mc2vr::belt {

interaction::Provider &interaction_provider();

} // namespace mc2vr::belt
