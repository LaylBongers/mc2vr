// VR belt items, the engine reads and calls — see belt_engine.hpp.

#include "vr/belt_engine.hpp"

#include <cstdio>

#include "game/camera.hpp"
#include "game/player.hpp"
#include "game/weapons.hpp"
#include "log.hpp"
#include "reimpl/player/throw_velocity.hpp"
#include "reimpl/weapons/inventory_secondary.hpp"
#include "reimpl/weapons/throwable_events.hpp"
#include "reimpl/weapons/weapon_trigger.hpp"

namespace mc2vr::belt::engine {

namespace {

using namespace game;
using math::Vec3;

uint8_t *find(uintptr_t store, uint32_t handle)
{
    return ComponentStore_FindData(reinterpret_cast<const void *>(store), handle);
}
uint32_t u32(const uint8_t *p, uintptr_t off) { return *reinterpret_cast<const uint32_t *>(p + off); }

uint8_t *equipment_link(uint32_t weapon, uint32_t human)
{
    return static_cast<uint8_t *>(
        Relation_FindRecord(reinterpret_cast<const void *>(g_Rel_RuntimeEquipmentLink), weapon, human));
}
const PhysicalLinkRecord *physical_link(uint32_t handle, uint32_t human)
{
    return static_cast<const PhysicalLinkRecord *>(
        Relation_FindRecord(reinterpret_cast<const void *>(g_Rel_RuntimePhysicalLink), handle, human));
}
RuntimeWeapon *runtime_weapon(uint32_t weapon)
{
    return reinterpret_cast<RuntimeWeapon *>(find(g_Store_RuntimeWeapon, weapon));
}

// Every weapon the human owns (its EquipmentLink records), as
// LuaHuman_GetAllWeapons walks them.
int owned_weapons(uint32_t human, uint32_t *out, int max)
{
    RelationIter it{};
    RelationIter_Begin(human, &it, reinterpret_cast<const void *>(g_Rel_RuntimeEquipmentLink), 0, 1);
    int n = 0;
    while (it.index >= 0) {
        if (n < max) out[n++] = RelationIter_Child(it);
        RelationIter_Next(&it);
    }
    RelationIter_End(it);
    return n;
}

bool is_secondary(uint32_t weapon)
{
    const uint8_t *eq = find(g_Store_Equipment, weapon);
    return eq != nullptr && u32(eq, equipment::kType) == 1;
}

// Logged once per (item, dock): its first time docked (whether the record
// resolves on the character, and the item's distance from it).
bool first_time(uint32_t key)
{
    static uint32_t seen[32];
    static int n = 0;
    for (int i = 0; i < n; i++) {
        if (seen[i] == key) return false;
    }
    if (n < 32) seen[n++] = key;
    return true;
}

void log_dock(uint32_t human, uint32_t weapon, uint32_t dock, uint32_t parent, uint8_t flags)
{
    alignas(16) float m[16] = {};
    const int found = Object_GetHardpointWorldMatrix(human, dock, m);
    Vec3 pos{};
    const bool posed = pose_of(weapon, &pos);
    const float d = posed && found ? math::distance(math::load3(m + 12), pos) : -1.0f;
    MC2VR_LOG("belt: %08X (name %08X, class %d, link flags %02X) on dock %08X (link parent %08X%s): hardpoint %s on the "
              "character at (%.3f %.3f %.3f) | item at (%.3f %.3f %.3f)%s, %.3f m from it",
              weapon, display_name(weapon), weapon_class(weapon), flags, dock, parent, hidden(weapon) ? ", hidden" : "",
              found ? "resolves" : "DOESN'T resolve", m[12], m[13], m[14], pos.x, pos.y, pos.z,
              posed ? "" : " (no pose)", d);
}

int count_secondaries(uint32_t human)
{
    uint32_t owned[kMaxOwned];
    const int n = owned_weapons(human, owned, kMaxOwned);
    int k = 0;
    for (int i = 0; i < n && i < kMaxOwned; i++) k += is_secondary(owned[i]) ? 1 : 0;
    return k;
}

} // namespace

bool hidden(uint32_t weapon)
{
    const uint8_t *inst = Object_GetSceneInstance(weapon);
    return inst == nullptr || (*reinterpret_cast<const uint16_t *>(inst + kInstanceFlags) & 1) != 0;
}

bool pose_of(uint32_t handle, Vec3 *pos)
{
    Pose pose{};
    if (!PoseStore_GetPoseByHandle(handle, &pose)) return false;
    *pos = math::load3(pose.pos);
    return true;
}

int secondaries(uint32_t human, Item *out, int max)
{
    uint32_t owned[kMaxOwned];
    const int n = owned_weapons(human, owned, kMaxOwned);
    int k = 0;
    for (int i = 0; i < n && i < kMaxOwned && k < max; i++) {
        const uint8_t *link = equipment_link(owned[i], human);
        if (link == nullptr || !is_secondary(owned[i])) continue;
        const uint8_t flags = link[equipment_link::kFlags];
        if ((flags & equipment_link::kTemporary) && !(flags & equipment_link::kKept)) continue;
        const uint32_t dock = u32(link, equipment_link::kHardpoint);
        out[k++] = {owned[i], dock, link_parent(human, owned[i]), available(human, owned[i])};
        if (dock != 0 && first_time(owned[i] ^ dock)) log_dock(human, owned[i], dock, out[k - 1].parent, flags);
    }
    return k;
}

void link_to(uint32_t human, uint32_t handle, uint32_t parent)
{
    PhysicalLinkRecord rec{};
    if (const PhysicalLinkRecord *old = physical_link(handle, human)) rec.local.serial = old->local.serial + 1;
    rec.parent_hash = parent;
    rec.child = handle;
    rec.local.quat[3] = 1.0f;
    Relation_Set(reinterpret_cast<const void *>(g_Rel_RuntimePhysicalLink), human, handle, handle, &rec);
}

uint32_t link_parent(uint32_t human, uint32_t handle)
{
    const PhysicalLinkRecord *pl = physical_link(handle, human);
    return pl != nullptr ? pl->parent_hash : 0;
}

void place(uint32_t human, uint32_t weapon, const char *why)
{
    if (weapon == 0 || equipment_link(weapon, human) == nullptr) return;
    reimpl::Inventory_PlaceSecondary(human, weapon);
    const uint8_t *link = equipment_link(weapon, human);
    const uint32_t dock = link != nullptr ? u32(link, equipment_link::kHardpoint) : 0;
    MC2VR_LOG("belt: %08X placed (%s): %s%08X, link parent %08X%s", weapon, why,
              link == nullptr ? "destroyed, " : dock != 0 ? "docked on " : "not docked (no slot), dock ", dock,
              link_parent(human, weapon), hidden(weapon) ? ", hidden" : ", shown");
}

Selection selection(uint32_t human)
{
    Selection s{};
    if (const uint8_t *inv = find(g_Store_RuntimeInventory, human)) {
        s.selected = u32(inv, runtime_inventory::kSecondary);
        s.previous = u32(inv, runtime_inventory::kPrevSecondary);
        s.previous_temp = u32(inv, runtime_inventory::kPrevTempSecondary);
        s.busy = u32(inv, runtime_inventory::kBusyWeapon);
        s.projectile = u32(inv, runtime_inventory::kHeldProjectile);
        s.locked = (inv[runtime_inventory::kFlags] & 8) != 0;
    }
    return s;
}

bool of_class(uint32_t weapon, WeaponClass c)
{
    const RuntimeWeapon *rw = runtime_weapon(weapon);
    return rw != nullptr && game::weapon_class(*rw) == c;
}

int weapon_class(uint32_t weapon)
{
    const RuntimeWeapon *rw = runtime_weapon(weapon);
    return rw != nullptr ? static_cast<int>(game::weapon_class(*rw)) : -1;
}

int reserve(uint32_t weapon)
{
    const RuntimeWeapon *rw = runtime_weapon(weapon);
    return rw != nullptr ? rw->reserve : -1;
}

uint8_t link_flags(uint32_t human, uint32_t weapon)
{
    const uint8_t *link = equipment_link(weapon, human);
    return link != nullptr ? link[equipment_link::kFlags] : 0;
}

uint32_t display_name(uint32_t weapon)
{
    const auto *rec = reinterpret_cast<const uint32_t *>(find(g_Store_DisplayName, weapon));
    return rec != nullptr ? *rec : 0;
}

uint32_t last_projectile(uint32_t weapon)
{
    const uint8_t *rw = find(g_Store_RuntimeWeapon, weapon);
    return rw != nullptr ? u32(rw, runtime_weapon::kLastProjectile) : 0;
}

bool available(uint32_t human, uint32_t weapon) { return weapon != 0 && reimpl::Secondary_Available(human, weapon); }
int targets(uint32_t human, uint32_t weapon) { return reimpl::Secondary_TriggerTargets(human, weapon); }

bool cycle(uint32_t human, const char *why, uint32_t *from, uint32_t *to)
{
    const Selection before = selection(human);
    *from = before.selected;
    *to = before.selected;
    const int n = count_secondaries(human);
    int steps = 0;
    bool ok = false;
    for (int i = 0; i < n; i++) {
        if (!reimpl::Inventory_SwitchSecondary(human, 0)) break;
        ok = true;
        steps++;
        *to = selection(human).selected;
        if (available(human, *to)) break;
    }
    const Selection after = selection(human);
    *to = after.selected;
    if (!ok) {
        MC2VR_LOG("belt: cycle (%s) refused by Inventory_SwitchSecondary: selected %08X -> %08X (busy %08X, held "
                  "projectile %08X, %s%d secondaries)",
                  why, before.selected, after.selected, before.busy, before.projectile, before.locked ? "locked, " : "",
                  n);
        return false;
    }
    MC2VR_LOG("belt: cycle (%s): %08X -> %08X (name %08X, class %d, reserve %d, %s) in %d switch(es) of %d "
              "secondaries | inv +4/+0x10/+0x14 %08X/%08X/%08X -> %08X/%08X/%08X",
              why, *from, *to, display_name(*to), weapon_class(*to), reserve(*to),
              available(human, *to) ? "available" : "NOT available: nothing is", steps, n, before.selected,
              before.previous, before.previous_temp, after.selected, after.previous, after.previous_temp);
    return true;
}

uint32_t begin_throw(uint32_t human, uint32_t weapon, uint32_t palm, const char **why)
{
    *why = nullptr;
    if (!reimpl::Weapon_CanFire(weapon)) {
        *why = !available(human, weapon) ? "not available (empty)" : "Weapon_CanFire refused (busy, locked or switching)";
        return 0;
    }
    if (!reimpl::Weapon_PullTriggerByHand(weapon)) {
        *why = "Weapon_PullTriggerByHand refused";
        return 0;
    }
    const uint32_t projectile = reimpl::Human_CreateExplosiveProp(human, palm);
    if (projectile == 0) {
        *why = "Human_CreateExplosiveProp spawned nothing";
        reimpl::Weapon_ReleaseTriggerByHand(weapon, g_WeaponFloat_MinusOne::get());
    }
    return projectile;
}

bool release_throw(uint32_t weapon, const Vec3 &dir, float speed)
{
    const float d[3] = {dir.x, dir.y, dir.z};
    Weapon_SetAimDir(weapon, d);
    return reimpl::Weapon_ReleaseTriggerByHand(weapon, speed);
}

bool detonate(uint32_t human, uint32_t weapon, const char **why)
{
    *why = nullptr;
    if (!reimpl::Weapon_CanFire(weapon)) {
        *why = "Weapon_CanFire refused";
        return false;
    }
    const bool fired = reimpl::Player_DetonateTrigger(human, weapon);
    if (!fired) *why = "Player_DetonateTrigger refused or Weapon_FireShot returned 0";
    return fired;
}

bool throw_velocity(uint32_t weapon, const Vec3 &aim, Vec3 *dir, float *speed, int *player0_plus0)
{
    const uint8_t *player = Player_GetByIndex(0);
    if (player == nullptr) return false;
    const float a[3] = {aim.x, aim.y, aim.z};
    float d[3];
    reimpl::Player_ComputeThrowVelocity(player, weapon, a, d, speed);
    *dir = {d[0], d[1], d[2]};
    if (player0_plus0 != nullptr) *player0_plus0 = *reinterpret_cast<const int32_t *>(player);
    return *speed > 0.0f;
}

bool player_aim(Vec3 *dir)
{
    const uint8_t *player = Player_GetByIndex(0);
    if (player == nullptr) return false;
    *dir = math::load3(reinterpret_cast<const float *>(player + player::kAimDir));
    return math::length(*dir) > 0.5f;
}

} // namespace mc2vr::belt::engine
