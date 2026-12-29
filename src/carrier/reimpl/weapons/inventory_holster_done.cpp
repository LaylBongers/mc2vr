// Inventory_OnHolsterDone — see inventory_holster_done.hpp.

#include "reimpl/weapons/inventory_holster_done.hpp"

#include "game/weapons.hpp"
#include "reimpl/weapons/inventory_common.hpp"
#include "reimpl/weapons/inventory_draw.hpp"
#include "reimpl/weapons/weapon_trigger.hpp"
#include "vr/weapons.hpp"

namespace mc2vr::reimpl {

using namespace game;
using namespace inventory;

void Inventory_OnHolsterDone(uint32_t human, uint32_t weapon)
{
    uint8_t *inv = find(g_Store_RuntimeInventory, human);
    if (inv == nullptr || (inv[runtime_inventory::kFlags] & 8)) return;
    uint32_t &primary = u32(inv, runtime_inventory::kPrimary);
    const uint32_t busy = u32(inv, runtime_inventory::kBusyWeapon);
    // VR: the other hand's busy gun doesn't block this one.
    if (busy != 0 && !weapons::other_hand_busy(human, busy, weapon != 0 ? weapon : primary)) {
        auto *rw = reinterpret_cast<RuntimeWeapon *>(find(g_Store_RuntimeWeapon, busy));
        if (rw == nullptr || (rw->flags26 & 3) != 0 || (rw->flags32 & 1) == 0) return;
        if (rw->flags26 & 0x10) reimpl::Weapon_ReleaseTrigger(busy, g_WeaponFloat_MinusOne::get(), 0);
        rw->flags32 &= 0xef;
    }
    if (weapon == 0) {
        weapon = primary;
        if (weapon == 0) return;
    }
    const uint32_t target = weapon;
    if (!Inventory_Unequip(weapon, human)) weapon = 0;
    uint8_t &flags = inv[runtime_inventory::kFlags];
    flags &= 0xfb;
    if (flags & 2) {
        flags &= 0xfd;
        if (!weapons::is_vr_player(human)) {
            reimpl::Inventory_DrawPending(human);
            u32(inv, runtime_inventory::kPrevPrimary) = weapon;
            return;
        }
        // VR: Inventory_DrawPending doesn't draw for the VR player, so fall
        // through to update inv +0 (re-elect the other hand's gun, or clear it).
    }
    // VR: only the unequipped gun leaves inv +0; the other hand's gun becomes active.
    if (!weapons::is_vr_player(human)) {
        primary = 0;
    } else if (primary == target) {
        primary = weapons::other_hand_gun(human, target);
        weapons::on_active_changed(human, target, primary, "unequip");
    }
    u32(inv, runtime_inventory::kPrevPrimary) = weapon;
}

} // namespace mc2vr::reimpl
