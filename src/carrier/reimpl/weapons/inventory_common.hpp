// Pieces the reimplemented inventory functions share, each inlined in every
// original that uses it (reimpl/weapons/inventory_*.cpp). Not an original
// function of its own.
#pragma once

#include <cstdint>

#include "game/camera.hpp"
#include "game/weapons.hpp"
#include "reimpl/weapons/weapon_trigger.hpp"
#include "vr/weapons.hpp"

namespace mc2vr::reimpl::inventory {

inline uint8_t *find(uintptr_t store, uint32_t handle)
{
    return game::ComponentStore_FindData(reinterpret_cast<const void *>(store), handle);
}

inline uint32_t &u32(uint8_t *p, uintptr_t off) { return *reinterpret_cast<uint32_t *>(p + off); }
inline uint32_t u32(const uint8_t *p, uintptr_t off) { return *reinterpret_cast<const uint32_t *>(p + off); }

inline uint8_t *equipment_link(uint32_t weapon, uint32_t human)
{
    return static_cast<uint8_t *>(game::Relation_FindRecord(
        reinterpret_cast<const void *>(game::g_Rel_RuntimeEquipmentLink), weapon, human));
}

// A thrown weapon's ammo test (Weapon_CanFire's class-1 check, also the
// availability of a thrown secondary, Secondary_Available): reserve left, an
// infinite template (WeaponThrown MaxAmmoReserve -1) or the owner in
// InfiniteAmmo; and an owner.
inline bool thrown_has_ammo(const game::RuntimeWeapon &rw, uint32_t weapon)
{
    if (rw.owner == 0) return false;
    if (rw.reserve > 0) return true;
    const uint8_t *thrown = find(game::g_Store_WeaponThrown, weapon);
    return (thrown != nullptr && static_cast<int32_t>(u32(thrown, game::weapon_thrown::kMaxReserve)) == -1) ||
           game::Relation_Contains(reinterpret_cast<const void *>(game::g_Rel_InfiniteAmmo), rw.owner) != 0;
}

// The check every inventory operation starts with: refused while the
// inventory is locked (flag 8), or while a busy weapon (inv +0x20) isn't a
// reloading gun; a reloading one has its trigger released and its
// needs-reload bit (0x10) cleared.
inline bool ready(uint8_t *inv)
{
    if (inv[game::runtime_inventory::kFlags] & 8) return false;
    const uint32_t busy = u32(inv, game::runtime_inventory::kBusyWeapon);
    if (busy == 0) return true;
    auto *rw = reinterpret_cast<game::RuntimeWeapon *>(find(game::g_Store_RuntimeWeapon, busy));
    if (rw == nullptr || game::weapon_class(*rw) != game::WeaponClass::kGun || (rw->flags32 & 1) == 0) return false;
    if (rw->flags26 & 0x10) reimpl::Weapon_ReleaseTrigger(busy, game::g_WeaponFloat_MinusOne::get(), 0);
    rw->flags32 &= 0xef;
    return true;
}

// VR (two hands, docs/weapons.md): ready() for an operation on the VR
// player's gun `affected` (0 = none in hand is affected, e.g. a draw into an
// empty hand): the busy weapon is the OTHER hand's in-hand gun, so the
// operation goes ahead and leaves it firing. Otherwise (every other human,
// or the busy gun is the affected one) the stock check.
inline bool ready_for(uint8_t *inv, uint32_t human, uint32_t affected)
{
    if (inv[game::runtime_inventory::kFlags] & 8) return false;
    const uint32_t busy = u32(inv, game::runtime_inventory::kBusyWeapon);
    if (busy != 0 && weapons::other_hand_busy(human, busy, affected)) return true;
    return ready(inv);
}

// Pose_Copy (0x00824a10): position and rotation, serial = max(both) + 1.
inline void pose_copy(game::Pose &dst, const game::Pose &src)
{
    for (int i = 0; i < 3; i++) dst.pos[i] = src.pos[i];
    for (int i = 0; i < 4; i++) dst.quat[i] = src.quat[i];
    dst.serial = (dst.serial > src.serial ? dst.serial : src.serial) + 1;
}

// The identity local pose the attaches use when there's no hardpoint (the
// serial bumped as the original's `+1` on its local).
inline void pose_identity(game::Pose &p)
{
    p.pos[0] = p.pos[1] = p.pos[2] = 0.0f;
    p.quat[0] = p.quat[1] = p.quat[2] = 0.0f;
    p.quat[3] = 1.0f;
    p.serial += 1;
}

// The local pose that puts a weapon's hardpoint `hash` on its parent
// hardpoint: the inverse of the hardpoint's matrix in weapon space, as a pose
// (serial 1), Pose_Copy'd into local. False (local untouched) when the weapon
// has no such hardpoint.
inline bool hardpoint_local(uint32_t hash, uint32_t weapon, game::Pose &local)
{
    alignas(16) float m[16];
    alignas(16) float inv[16];
    if (game::Object_GetHardpointLocalMatrix(hash, weapon, m) == 0) return false;
    const float *r = game::Matrix_MakeWorldToView(m, inv);
    game::Pose temp;
    temp.pos[0] = r[12];
    temp.pos[1] = r[13];
    temp.pos[2] = r[14];
    temp.serial = 1;
    game::FUN_00823400(r, temp.quat);
    pose_copy(local, temp);
    return true;
}

// The RuntimePhysicalLink record an attach writes ({parent, child, local});
// the record copy bumps the serial once more (FUN_00521490, 0x00824a10's
// record form).
inline void set_physical_link(uint32_t human, uint32_t weapon, uint32_t parent, const game::Pose &local)
{
    game::PhysicalLinkRecord rec{};
    rec.parent_hash = parent;
    rec.child = weapon;
    pose_copy(rec.local, local);
    game::Relation_Set(reinterpret_cast<const void *>(game::g_Rel_RuntimePhysicalLink), human, weapon, weapon, &rec);
}

// Hides an object (its instance record's hidden bit), as the attaches do for
// a weapon with no parent; the static guard is the original's.
inline void hide(uint8_t *instance)
{
    if (instance != nullptr) *reinterpret_cast<uint16_t *>(instance + game::kInstanceFlags) |= 1;
}
// Shows an object again (clears the hidden bit), as Inventory_DropWeapon does.
inline void show(uint8_t *instance)
{
    if (instance != nullptr) *reinterpret_cast<uint16_t *>(instance + game::kInstanceFlags) &= ~1;
}
inline void touch_static_guard()
{
    using G = game::g_StaticGuard_0198d180;
    if ((G::get() & 1) == 0) G::set(G::get() | 1);
}

} // namespace mc2vr::reimpl::inventory
