// Inventory_SwitchPrimary — see inventory_switch.hpp.

#include "reimpl/weapons/inventory_switch.hpp"

#include "game/weapons.hpp"
#include "reimpl/weapons/inventory_draw.hpp"
#include "reimpl/weapons/weapon_trigger.hpp"
#include "vr/weapons.hpp"

namespace mc2vr::reimpl {

using namespace game;

bool Inventory_SwitchPrimary(uint32_t human, uint32_t weapon)
{
    if (weapons::picker_locked(human)) return false;

    uint8_t *inv = ComponentStore_FindData(reinterpret_cast<const void *>(g_Store_RuntimeInventory), human);
    if (inv == nullptr) return false;
    uint8_t &flags = inv[runtime_inventory::kFlags];
    if (flags & 8) return false;
    auto field = [inv](uintptr_t off) -> uint32_t & { return *reinterpret_cast<uint32_t *>(inv + off); };
    const uint32_t busy = field(runtime_inventory::kBusyWeapon);
    if (busy != 0) {
        auto *rw = reinterpret_cast<RuntimeWeapon *>(
            ComponentStore_FindData(reinterpret_cast<const void *>(g_Store_RuntimeWeapon), busy));
        if (rw == nullptr || (rw->flags26 & 3) != 0 || (rw->flags32 & 1) == 0) return false;
        if (rw->flags26 & 0x10) reimpl::Weapon_ReleaseTrigger(busy, g_WeaponFloat_MinusOne::get(), 0);
        rw->flags32 &= 0xef;
    }
    if ((flags & 6) != 0 || field(runtime_inventory::kNetAnimId) != 0) return false;
    uint32_t &primary = field(runtime_inventory::kPrimary);
    uint32_t &pending = field(runtime_inventory::kPrevPrimary);
    if (weapon != 0 && primary == weapon) return true;

    if (FUN_006cda20(human) && Inventory_PickNextPrimary(human, 0, 0, primary) == 0) return false;
    flags |= 4;
    if (weapon != 0) pending = weapon;
    if (primary != 0) {
        flags |= 2;
        if (Inventory_HolsterPrimary(human)) return true;
        flags &= 0xf9;
        return false;
    }
    if (pending == 0) {
        pending = Inventory_PickNextPrimary(human, 0, 0, 0);
        if (pending == 0) {
            flags &= 0xfb;
            return false;
        }
    }
    return reimpl::Inventory_DrawPending(human);
}

} // namespace mc2vr::reimpl
