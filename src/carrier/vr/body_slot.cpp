// The VR body slots' shared plumbing — see body_slot.hpp.

#include "vr/body_slot.hpp"

#include "game/camera.hpp"
#include "game/player.hpp"
#include "log.hpp"
#include "reimpl/player/throw_velocity.hpp"
#include "reimpl/weapons/throwable_events.hpp"
#include "reimpl/weapons/weapon_trigger.hpp"

namespace mc2vr::body_slot {

namespace {

using namespace game;
using interaction::kHands;
using math::Vec3;

const PhysicalLinkRecord *physical_link(uint32_t handle, uint32_t human)
{
    return static_cast<const PhysicalLinkRecord *>(
        Relation_FindRecord(reinterpret_cast<const void *>(g_Rel_RuntimePhysicalLink), handle, human));
}

const char *hand_name(int h) { return interaction::hand_name(h); }

constexpr float kPalmOutX[kHands] = {1.0f, -1.0f};

} // namespace

const char *const kAimAxis[kHands] = {"grip +X (out of the left palm)", "grip -X (out of the right palm)"};

int palm_hand(uint32_t parent)
{
    for (int h = 0; h < kHands; h++) {
        if (parent != 0 && parent == kPalm[h]) return h;
    }
    return -1;
}

bool hidden(uint32_t handle)
{
    const uint8_t *inst = Object_GetSceneInstance(handle);
    return inst == nullptr || (*reinterpret_cast<const uint16_t *>(inst + kInstanceFlags) & 1) != 0;
}

bool pose_of(uint32_t handle, Vec3 *pos)
{
    Pose pose{};
    if (!PoseStore_GetPoseByHandle(handle, &pose)) return false;
    *pos = math::load3(pose.pos);
    return true;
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

uint32_t begin_throw(uint32_t human, uint32_t weapon, uint32_t palm, bool available, const char **why)
{
    *why = nullptr;
    if (!reimpl::Weapon_CanFire(weapon)) {
        *why = !available ? "not available (empty)" : "Weapon_CanFire refused (busy, locked or switching)";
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

Vec3 Aims::of(const interaction::Frame &f, int h)
{
    if (f.grip_ok(h)) {
        const Vec3 stage = math::rotate(f.hand[h].grip.rot, Vec3{kPalmOutX[h], 0.0f, 0.0f});
        Vec3 world;
        if (math::normalize(math::rotate(f.stage_to_world, stage), &world)) {
            last_[h] = world;
            ok_[h] = true;
        }
    }
    if (ok_[h]) return last_[h];
    Vec3 d{0.0f, 0.0f, 1.0f};
    player_aim(&d);
    return d;
}

bool Thrower::throw_now(const interaction::Frame &f, int h, uint32_t weapon, uint32_t from, Vec3 *origin, Vec3 *dir,
                        float *speed, Vec3 *hand_dir, int *plus0)
{
    if (!pose_of(from, origin)) {
        if (!f.hand[h].palm_ok) return false;
        *origin = f.hand[h].palm;
    }
    *hand_dir = aims_.of(f, h);
    return throw_velocity(weapon, *hand_dir, dir, speed, plus0);
}

uint32_t Thrower::pull(const interaction::Frame &f, int h, uint32_t human, uint32_t weapon, bool available,
                       int reserve)
{
    const char *why = nullptr;
    const uint32_t projectile = begin_throw(human, weapon, kPalm[h], available, &why);
    if (projectile == 0) {
        MC2VR_LOG("%s: %s hand's trigger on %08X: no throw (%s; reserve %d) | frame %llu", prefix_, hand_name(h),
                  weapon, why != nullptr ? why : "?", reserve, (unsigned long long)f.number);
        return 0;
    }
    pulled_[h] = f.number;
    MC2VR_LOG("%s: %s hand pulled %08X: projectile %08X in the %s palm (link parent %08X), fuse running | frame %llu",
              prefix_, hand_name(h), weapon, projectile, hand_name(h), link_parent(human, projectile),
              (unsigned long long)f.number);
    return projectile;
}

void Thrower::aim(const interaction::Frame &f, interaction::Publisher &out, int h, uint32_t weapon, uint32_t from)
{
    Vec3 origin, dir, hand_dir;
    float speed = 0.0f;
    if (!throw_now(f, h, weapon, from, &origin, &dir, &speed, &hand_dir, nullptr)) return;
    interaction::Aim a;
    a.on = true;
    a.origin = origin;
    a.velocity = dir * speed;
    out.aim(h, a);
}

void Thrower::throw_it(const interaction::Frame &f, int h, uint32_t human, uint32_t weapon, uint32_t projectile)
{
    Vec3 origin, dir, hand_dir;
    float speed = 0.0f;
    int plus0 = 0;
    if (!throw_now(f, h, weapon, projectile, &origin, &dir, &speed, &hand_dir, &plus0)) {
        dir = {0.0f, -1.0f, 0.0f};
        speed = -1.0f;  // no throw computed: a drop
    }
    const bool ok = release_throw(weapon, dir, speed);
    const uint8_t *inv = ComponentStore_FindData(reinterpret_cast<const void *>(g_Store_RuntimeInventory), human);
    const uint32_t held = inv != nullptr ? *reinterpret_cast<const uint32_t *>(inv + runtime_inventory::kHeldProjectile) : 0;
    MC2VR_LOG("%s: %s hand threw %08X's projectile %08X%s after %llu frames: hand dir (%.2f %.2f %.2f) -> dir (%.2f "
              "%.2f %.2f) at %.1f m/s (aim %s, player +0 = %d) from (%.2f %.2f %.2f) | after: inv +0x1c %08X | frame "
              "%llu",
              prefix_, hand_name(h), weapon, projectile, ok ? "" : " (Weapon_ReleaseTriggerByHand REFUSED)",
              (unsigned long long)(f.number - pulled_[h]), hand_dir.x, hand_dir.y, hand_dir.z, dir.x, dir.y, dir.z,
              speed, kAimAxis[h], plus0, origin.x, origin.y, origin.z, held, (unsigned long long)f.number);
}

void Thrower::drop(const interaction::Frame &f, int h, uint32_t weapon, uint32_t projectile, const char *why)
{
    const bool ok = release_throw(weapon, Vec3{0.0f, -1.0f, 0.0f}, -1.0f);
    MC2VR_LOG("%s: %s hand dropped %08X's live projectile %08X (%s)%s | frame %llu", prefix_, hand_name(h), weapon,
              projectile, why, ok ? "" : " (Weapon_ReleaseTriggerByHand REFUSED)", (unsigned long long)f.number);
}

interaction::Interactable slot_item(const interaction::Frame &f, uint16_t kind, uint32_t id, int priority,
                                    const Vec3 &pos, float reach)
{
    interaction::Interactable x;
    x.kind = kind;
    x.id = id;
    x.priority = priority;
    x.has_point = true;
    x.point = pos;
    x.indicator = true;
    x.prompt = true;
    x.reach = reach;
    for (int h = 0; h < kHands; h++) {
        if (!f.hand[h].palm_ok) continue;
        x.hand[h].dist = math::distance(x.point, f.hand[h].palm);
        x.hand[h].ok = x.hand[h].dist < reach;
        x.hand[h].has_point = true;
        x.hand[h].point = x.point;
    }
    return x;
}

void claim_use(interaction::Publisher &out, int h, uint16_t kind, uint32_t id, int priority)
{
    interaction::Claim c;
    c.button = interaction::Button::kUse;
    c.hand = h;
    c.priority = priority;
    c.kind = kind;
    c.id = id;
    out.claim(c);
}

} // namespace mc2vr::body_slot
