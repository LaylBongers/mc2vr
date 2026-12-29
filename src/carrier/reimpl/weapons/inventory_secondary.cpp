// Inventory_SwitchSecondary and the VR secondary slot's rules — see
// inventory_secondary.hpp.

#include "reimpl/weapons/inventory_secondary.hpp"

#include "game/weapons.hpp"
#include "reimpl/weapons/inventory_common.hpp"
#include "reimpl/weapons/inventory_holster.hpp"

namespace mc2vr::reimpl {

using namespace game;
using namespace inventory;

namespace inv_ = runtime_inventory;

bool Inventory_SwitchSecondary(uint32_t human, uint32_t weapon)
{
    uint8_t *inv = find(g_Store_RuntimeInventory, human);
    if (inv == nullptr || !ready(inv)) return false;
    uint32_t &selected = u32(inv, inv_::kSecondary);
    uint32_t &previous = u32(inv, inv_::kPrevSecondary);
    uint32_t &previous_temp = u32(inv, inv_::kPrevTempSecondary);
    if (selected == weapon) return true;
    auto swap = [](uint32_t &a, uint32_t &b) {
        const uint32_t t = a;
        a = b;
        b = t;
    };

    bool kept = false;
    uint32_t old = 0;  // the old selection, if unequipped
    if (selected != 0) {
        if (const uint8_t *link = equipment_link(selected, human)) {
            kept = (link[equipment_link::kFlags] & equipment_link::kKept) != 0;
        }
        if (game::Inventory_Unequip(selected, human)) old = selected;
    }
    if (weapon != 0) {
        if (previous != weapon) swap(previous, previous_temp);
        if (previous == 0) previous = weapon;
    } else if (!kept) {
        if (previous == 0) previous = Inventory_PickNextPrimary(human, 1, 0, selected);
    } else if (Relation_FindRecord(reinterpret_cast<const void *>(g_Rel_ObjectLabel), kTriggerNameThrown, previous) ==
               nullptr) {
        swap(previous, previous_temp);
    }
    if (previous == 0) {
        // Nothing to switch to: the unequipped one goes to +0x10, the
        // selection is empty.
        if (old != 0) {
            swap(selected, previous);
            // VR: it isn't the selection any more: off the dock.
            Inventory_PlaceSecondary(human, old);
        }
        return false;
    }
    selected = previous;
    if (previous_temp != 0) {
        previous = previous_temp;
        previous_temp = old;
    } else {
        previous = old;
    }
    Inventory_PutInHand(selected, human, true);
    if (auto *rw = reinterpret_cast<RuntimeWeapon *>(find(g_Store_RuntimeWeapon, selected))) rw->flags26 &= 0xef;
    // VR (the secondary slot): the old selection leaves the dock, then the new one
    // takes it if available (one dock: the old one must free it first).
    if (old != 0 && old != selected) Inventory_PlaceSecondary(human, old);
    Inventory_PlaceSecondary(human, selected);
    return true;
}

int Secondary_TriggerTargets(uint32_t human, uint32_t weapon)
{
    const auto *rw = reinterpret_cast<const RuntimeWeapon *>(find(g_Store_RuntimeWeapon, weapon));
    const uint8_t *trigger = find(g_Store_WeaponTrigger, weapon);
    if (rw == nullptr || weapon_class(*rw) != WeaponClass::kTrigger || trigger == nullptr) return -1;
    const uint32_t name = u32(trigger, weapon_trigger::kTriggerName);
    const bool broadcast = (trigger[weapon_trigger::kFlags] & 1) != 0;
    // TriggerEvent_Dispatch's walk: the relation by child = the TriggerName,
    // a row's record +0 = the thrower.
    RelationIter it{};
    RelationIter_Begin(name, &it, reinterpret_cast<const void *>(g_Rel_ProjectileOwner), 0, 0);
    int n = 0;
    while (it.index >= 0) {
        const uint8_t *rec = RelationIter_Record(it);
        if (rec != nullptr && (broadcast || u32(rec, 0) == human)) n++;
        RelationIter_Next(&it);
    }
    RelationIter_End(it);
    return n;
}

bool Secondary_Available(uint32_t human, uint32_t weapon)
{
    const auto *rw = reinterpret_cast<const RuntimeWeapon *>(find(g_Store_RuntimeWeapon, weapon));
    if (rw == nullptr) return false;
    switch (weapon_class(*rw)) {
    case WeaponClass::kThrown: return thrown_has_ammo(*rw, weapon);
    case WeaponClass::kTrigger: return Secondary_TriggerTargets(human, weapon) > 0;
    default: return true;
    }
}

bool Secondary_Docks(uint32_t human, uint32_t weapon)
{
    const uint8_t *inv = find(g_Store_RuntimeInventory, human);
    return inv != nullptr && weapon != 0 && u32(inv, inv_::kSecondary) == weapon && Secondary_Available(human, weapon);
}

void Inventory_PlaceSecondary(uint32_t human, uint32_t weapon)
{
    uint8_t *link = weapon != 0 ? equipment_link(weapon, human) : nullptr;
    const uint8_t *eq = find(g_Store_Equipment, weapon);
    const uint8_t *inv = find(g_Store_RuntimeInventory, human);
    if (link == nullptr || eq == nullptr || inv == nullptr || u32(eq, equipment::kType) != 1) return;
    // (A plain temporary isn't placed: the holster placement destroys it.)
    const uint8_t flags = link[equipment_link::kFlags];
    if ((flags & equipment_link::kTemporary) && !(flags & equipment_link::kKept)) return;
    Inventory_AttachToHolster(weapon, human, link);
    if (u32(link, equipment_link::kHardpoint) == 0) return;
    const bool shown = u32(inv, inv_::kVisibilityMode) != 1 && (inv[inv_::kFlags] & 8) == 0;
    Weapon_SetVisible(weapon, shown ? 1u : 0u);
}

} // namespace mc2vr::reimpl
