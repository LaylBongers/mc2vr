// The support slot (docs/support_slot.md), a body slot (vr/body_slot.hpp,
// docs/body_slots.md): the player's supports (airstrikes, drops, the
// helicopter pickup, mission supports) on HP_VR_Support, shown as the object
// the selected one would put into the hand: its designator. A provider of the
// VR interaction system (vr/interaction.hpp), named "support". Update thread
// (the game thread: the player update's interaction stage).
//
// The split (docs/reverse_engineering/support_menu.md#rules-and-widget): the
// support data and rules (the list, CanTrigger, TriggerItem, Commence,
// designation, payment) are reused; the stock menu widget (selection, HUD) is
// flat play's and VR neither drives nor shows it; the front end is ours:
//   - the script module MrxVrSupport (assets/scripts/) owns the shared
//     CanTrigger / TriggerItem rules (used by both the stock menu and VR),
//     publishes the menu's list read-only (on_list: name, icon, designator
//     template, refusal reason), and activates an entry synchronously
//     (MrxVrSupport.Activate via script_api::call_module, bDeferrable = 0);
//   - the slot owns the selection (an index into the list and its name,
//     re-resolved when the list changes), the cycle, and the display prop
//     (a single generic MC2VR Slot Display prop whose model is taken directly
//     from the designator template's stock ModelName via g_Rel_ObjectModel,
//     as LuaJunk_SpawnWithModel does) on the hardpoint or in the hand.
//
// The provider (grab = activate):
//   - Available while the engine lets the support menu's opener reach the
//     controls (interaction::kActionSupport), the inventory isn't locked and
//     the list has entries; the slot is offered only while the designator
//     could be equipped (reimpl::Inventory_CanEquipTemporaryWeapon).
//   - Grab: the selection is called up synchronously in the same pass:
//     weapons::expect_temporary is scoped strictly around MrxVrSupport.Activate.
//     The reimplemented equip puts the designator into that palm and writes
//     the hand record (source support): the hand holds the designator itself
//     immediately on the same frame. For a refused entry (or a trigger-class
//     placeholder like the satellite), the hand holds the display with the
//     entry's name and reason; if a subsequent list refresh clears a list-level
//     refusal, it activates once then.
//   - The trigger is the designator's own (vr/hand_use): thrown = press
//     pulls (hiding the designator weapon while its projectile cooks in the
//     palm), release throws; gun = the per-hand trigger (the laser held 1 s
//     completes); trigger-class (satellite) = placeholder (not activated).
//   - The holding hand's use button: instant cancel (Inventory_OnHolsterDone)
//     and synchronous activation of the next entry with a designator into the
//     same hand.
//   - Release (the grip): the designator by its source (hand_use::release:
//     a live projectile dropped, else instant unequip, free); the display goes
//     back. A designator thrown, completed or removed by the engine ends the
//     hold.
#pragma once

#include <cstdint>

namespace mc2vr::interaction {
class Provider;
}

namespace mc2vr::support_slot {

interaction::Provider &interaction_provider();

// ---- read-only hold state (update thread) ----
// The hand currently holding either a support designator or display prop
// (0 = left, 1 = right), or -1 when nothing from the support slot is held.
int held_hand();
// True when a held support designator currently has a live (cooking) projectile.
bool has_live_projectile();

// ---- the script side (vr/script_api; the Lua thread = the update thread) ----
inline constexpr int kMaxEntries = 32;
// One entry of the menu's list: its name and icon, the designator template
// its activation would equip ("" = none: the support starts at once), and why
// CanTrigger would refuse it now ("" = it wouldn't: fuel, cash, zero,
// disabled, the support's denial condition).
struct Entry {
    const char *name, *icon, *designator, *reason;
};
// Vr.SetSupportList: the whole list, in the menu's order.
void on_list(const Entry *entries, int n);
// Vr.SupportActivated: MrxVrSupport.Activate's synchronous status report
// (called during script_api::call_module).
void on_activated(int hand, bool ok, const char *reason);
// World reload / Lua state re-init (script_api::on_lua_state_ready): clears
// stale list entries and provider state from the previous world.
void on_world_reset();

} // namespace mc2vr::support_slot
