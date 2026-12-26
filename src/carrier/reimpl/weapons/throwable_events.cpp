// Human_CreateExplosiveProp, Human_EnterThrowState, Player_DetonateTrigger —
// see throwable_events.hpp.

#include "reimpl/weapons/throwable_events.hpp"

#include "game/weapons.hpp"
#include "reimpl/weapons/inventory_common.hpp"
#include "reimpl/weapons/weapon_trigger.hpp"

namespace mc2vr::reimpl {

using namespace game;
using namespace inventory;

namespace inv_ = runtime_inventory;

uint32_t Human_CreateExplosiveProp(uint32_t human, uint32_t palm)
{
    Inventory_SpawnHeldProjectile(human);
    const uint8_t *inv = find(g_Store_RuntimeInventory, human);
    const uint32_t projectile = inv != nullptr ? u32(inv, inv_::kHeldProjectile) : 0;
    if (projectile == 0) return 0;
    // VR: into the tracked hand's palm (the spawn linked it to the
    // bLeftHanded palm), the spawn's identity local.
    const auto *old = static_cast<const PhysicalLinkRecord *>(
        Relation_FindRecord(reinterpret_cast<const void *>(g_Rel_RuntimePhysicalLink), projectile, human));
    if (old == nullptr || old->parent_hash != palm) {
        Pose local{};
        if (old != nullptr) local.serial = old->local.serial;
        pose_identity(local);
        set_physical_link(human, projectile, palm, local);
    }
    return projectile;
}

void Human_EnterThrowState(uint32_t human, uint32_t weapon)
{
    uint8_t *inv = find(g_Store_RuntimeInventory, human);
    auto *rw = reinterpret_cast<uint8_t *>(find(g_Store_RuntimeWeapon, weapon));
    if (inv == nullptr || rw == nullptr) return;
    rw[runtime_weapon::kThrowState] &= 0xfc;
    const uint8_t *thrown = find(g_Store_WeaponThrown, weapon);
    if (thrown != nullptr && u32(thrown, weapon_thrown::kTriggerTemplate) != 0) {
        u32(inv, inv_::kBusyWeapon) = 0;
        Inventory_EquipTemporaryWeapon(human, u32(thrown, weapon_thrown::kTriggerTemplate), 0, 0, 1, 0);
    }
}

bool Player_DetonateTrigger(uint32_t human, uint32_t weapon)
{
    uint8_t *inv = find(g_Store_RuntimeInventory, human);
    auto *rw = reinterpret_cast<RuntimeWeapon *>(find(g_Store_RuntimeWeapon, weapon));
    if (inv == nullptr || rw == nullptr || weapon_class(*rw) != WeaponClass::kTrigger) return false;
    if (u32(inv, inv_::kBusyWeapon) != 0) return false;
    Weapon_PullTriggerByHand(weapon);
    const bool fired = Weapon_FireShot(weapon, rw, nullptr, nullptr);
    reimpl::Weapon_ReleaseTrigger(weapon, g_WeaponFloat_MinusOne::get(), 0);
    u32(inv, inv_::kBusyWeapon) = 0;
    return fired;
}

} // namespace mc2vr::reimpl
