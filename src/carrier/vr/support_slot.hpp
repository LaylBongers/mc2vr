// The support slot (docs/support_slot.md), a body slot (vr/body_slot.hpp,
// docs/body_slots.md): the player's supports (airstrikes, drops, the
// helicopter pickup, mission supports) on HP_VR_Support, shown as the object
// the selected one would put into the hand: its designator. A provider of the
// VR interaction system (vr/interaction.hpp), named "support". Update thread
// (the game thread: the player update's interaction stage).
//
// The split (docs/reverse_engineering/support_menu.md#rules-and-widget): the
// support data and rules (the list, Trigger's checks, TriggerItem, Commence,
// designation, payment) are the game's and are reused; the stock menu widget
// (selection, HUD) is flat play's and VR neither drives nor shows it; the
// front end is ours:
//   - the script module MrxVrSupport (assets/scripts/) publishes the menu's
//     list read-only (on_list: name, icon, the designator template, why the
//     menu's Trigger would refuse it) and fires an entry for a hand through
//     the menu's own CanTrigger / TriggerItem (MrxVrSupport.Activate, called
//     the engine's way: script_api::call_module, deferred to the script
//     update), answering with on_activated;
//   - the slot owns the selection (an index into the list and its name,
//     re-resolved when the list changes), the cycle and the display prop
//     (the designator template's VrSlotDisplay row) on the hardpoint or in
//     the hand.
//
// The provider (grab = activate):
//   - Available while the engine lets the support menu's opener reach the
//     controls (interaction::kActionSupport), the inventory isn't locked and
//     the list has entries; the slot is offered only while the designator
//     could be equipped (reimpl::Inventory_CanEquipTemporaryWeapon).
//   - Grab: the selection is called up at once: weapons::expect_temporary
//     names the hand, then MrxVrSupport.Activate (Trigger's checks,
//     TriggerItem with the pull off). The reimplemented equip puts the
//     designator into that palm and writes the hand record (source support):
//     the hand holds the designator itself from then on. Until it's out, or
//     for a refused entry, the hand holds the display with the entry's name
//     or reason; a refusal that clears (the periodic refresh) activates then.
//   - The trigger is the designator's own (vr/hand_use): thrown = press
//     pulls, release throws; gun = the per-hand trigger (the laser held 1 s
//     completes); satellite = nothing yet.
//   - The holding hand's use button: cancel (the stock switch away) and call
//     up the next entry with a designator into the same hand.
//   - Release (the grip): the designator by its source (hand_use::release:
//     a live projectile dropped, else removed, free); the display goes back.
//     A designator thrown, completed or removed by the engine ends the hold.
#pragma once

#include <cstdint>

namespace mc2vr::interaction {
class Provider;
}

namespace mc2vr::support_slot {

interaction::Provider &interaction_provider();

// ---- the script side (vr/script_api; the Lua thread = the update thread) ----
inline constexpr int kMaxEntries = 32;
// One entry of the menu's list: its name and icon, the designator template
// its activation would equip ("" = none: the support starts at once), and why
// the menu's Trigger would refuse it now ("" = it wouldn't: fuel, cash, zero,
// disabled, the support's denial condition).
struct Entry {
    const char *name, *icon, *designator, *reason;
};
// Vr.SetSupportList: the whole list, in the menu's order.
void on_list(const Entry *entries, int n);
// Vr.SupportActivated: the answer to MrxVrSupport.Activate for hand (0
// left, 1 right): whether the support was commenced, else why not.
void on_activated(int hand, bool ok, const char *reason);

} // namespace mc2vr::support_slot
