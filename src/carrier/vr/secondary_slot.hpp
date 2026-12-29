// The secondary slot (docs/secondary_slot.md), a body slot
// (vr/body_slot.hpp, docs/body_slots.md): the VR player's secondaries
// (grenade, C4, the C4 detonator) on HP_VR_Secondary: the selected one, if
// available, docked there; grabbed from there with a tracked hand, used from
// the hand, returned on release. A provider of the VR interaction system
// (vr/interaction.hpp), named "secondary". Update thread. The engine reads
// and calls: vr/secondary_slot_engine.{hpp,cpp}, vr/body_slot.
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
//     placed (docked); unavailable -> once nothing is busy, the slot's cycle
//     to the next available one (a fired detonator is destroyed by the stock
//     switch); nothing available -> nothing docked. So a throw of the last
//     grenade moves on, a C4 throw leaves the detonator (the engine selects
//     it) and the detonator goes when nothing is left to set off.
//   - Interactable: the docked secondary at its world pose, for a palm within
//     kReach; priority between the slot draw and the ground guns.
//   - Holds: the hand record's secondaries (weapons::held, source
//     secondary), with the projectile (inv +0x1c) while the held one is the
//     busy weapon. Activate links the item to the palm (EquipmentLink +4
//     stays the dock) and writes the record (weapons::take_in_hand).
//   - Use and release (vr/hand_use): a thrown item is the by-hand throw (the
//     press pulls the projectile into this hand, cooking from now; the item
//     goes back by the dock rule while the hand holds the projectile; the
//     release throws it with the game's speed along the hand's aim); a
//     trigger item detonates (Player_DetonateTrigger). The docked item isn't
//     offered while a hand holds it.
//   - The holding hand's use button (interaction Button::kUse, that hand's
//     primary button): claimed while the hand holds a secondary; its press
//     is the slot's cycle, and the hand takes the new selection.
//   - The aim indicator: while a thrown item is held, its release (origin,
//     speed · direction) as interaction::Aim.
//   - Release (the grip): hand_use::release (back by the dock rule; a live
//     projectile dropped). Also when the provider stops taking part (hands
//     inactive, a seat).
#pragma once

namespace mc2vr::interaction {
class Provider;
}

namespace mc2vr::secondary_slot {

interaction::Provider &interaction_provider();

} // namespace mc2vr::secondary_slot
