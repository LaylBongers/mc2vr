// VR belt items (docs/belt.md): the VR player's secondaries (grenades, C4)
// on their body docks, visible, grabbed from there with a tracked hand and
// returned to their dock on release. A provider of the VR interaction system
// (vr/interaction.hpp). Update thread.
//
// The docks are the engine's own holster mechanism: hardpoint records on the
// player models (assets/rigs/player_gear.toml) named by EquipmentDock rows of
// the explosive templates (assets/templates/*.toml), so the stock give and
// holster placement put each owned secondary on its dock (EquipmentLink +4 =
// the dock), and the per-frame visibility pass shows it on foot. The
// reimplemented equip keeps a docked secondary there when it's selected
// (reimpl/weapons/inventory_draw.cpp).
//
// First pass: hold and return only, no use (no throw):
//   - Interactables: each docked secondary that's shown, at its world pose,
//     for a palm within kReach; priority between the slot draw and the
//     ground guns.
//   - Activate: the item's physical link is re-parented to the hand's palm
//     (identity local: the item's origin in the palm). EquipmentLink +4 stays
//     the dock, so every engine path that re-places it (a wake, a load, the
//     selection) puts it back on the belt; the provider reads holds from the
//     link's parent each frame.
//   - Release: back to its dock (the holster placement by +4).
//   - While the hands don't follow the controllers or the player isn't on
//     foot (the provider doesn't take part), a held item goes back to its
//     dock.
#pragma once

namespace mc2vr::interaction {
class Provider;
}

namespace mc2vr::belt {

interaction::Provider &interaction_provider();

} // namespace mc2vr::belt
