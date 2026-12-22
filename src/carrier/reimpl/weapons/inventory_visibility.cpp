// Inventory_SetWeaponVisibility — see inventory_visibility.hpp.

#include "reimpl/weapons/inventory_visibility.hpp"

#include "game/weapons.hpp"
#include "reimpl/weapons/inventory_common.hpp"

namespace mc2vr::reimpl {

using namespace game;
using namespace inventory;

void Inventory_SetWeaponVisibility(uint32_t human, uint32_t mode)
{
    uint8_t *inv = find(g_Store_RuntimeInventory, human);
    if (inv == nullptr || (inv[runtime_inventory::kFlags] & 8)) return;
    RelationIter it{};
    RelationIter_Begin(human, &it, reinterpret_cast<const void *>(g_Rel_RuntimeEquipmentLink), 0, 1);
    while (it.index >= 0) {
        const uint32_t weapon = RelationIter_Child(it);
        const uint8_t *link = RelationIter_Record(it);
        bool visible = mode != 1;
        if (mode == 2) {
            const uint8_t *eq = find(g_Store_Equipment, weapon);
            // In hand: inv +0, or (two hands) any link flagged in hand.
            const bool in_hand = weapon == u32(inv, runtime_inventory::kPrimary) ||
                                 (link != nullptr && (link[equipment_link::kFlags] & equipment_link::kInHand) != 0);
            if (eq != nullptr && u32(eq, equipment::kType) == 0 && !in_hand) visible = false;
        }
        // (The original reads +4 of a null record past the count; skipped here.)
        if (link != nullptr && u32(link, equipment_link::kHardpoint) != 0) Weapon_SetVisible(weapon, visible ? 1u : 0u);
        if (!visible) {
            if (auto *rw = reinterpret_cast<RuntimeWeapon *>(find(g_Store_RuntimeWeapon, weapon))) {
                Weapon_ResetOnHide(rw, weapon);
            }
        }
        RelationIter_Next(&it);
    }
    u32(inv, runtime_inventory::kVisibilityMode) = mode;
    RelationIter_End(it);
}

} // namespace mc2vr::reimpl
