// Weapon_UpdateFire — see weapon_update_fire.hpp.

#include "reimpl/weapons/weapon_update_fire.hpp"

#include <cstring>

#include "game/camera.hpp"
#include "game/hud.hpp"
#include "reimpl/weapons/weapon_scatter.hpp"
#include "reimpl/weapons/weapon_trigger.hpp"
#include "vr/weapons.hpp"

namespace mc2vr::reimpl {

namespace {

using namespace game;

uint8_t *find(uintptr_t store, uint32_t handle)
{
    return ComponentStore_FindData(reinterpret_cast<const void *>(store), handle);
}
template <class T>
T &at(uint8_t *p, uintptr_t off)
{
    return *reinterpret_cast<T *>(p + off);
}

void copy3(float *dst, const float *src)
{
    dst[0] = src[0];
    dst[1] = src[1];
    dst[2] = src[2];
}

// The original's [esp+0x34] stack buffer: the minimum-shot message, then the
// muzzle pose, or the mounted mode's output.
union Slot34 {
    Pose pose;
    struct {
        uint32_t weapon, kind, zero;
        float a, b, c, d;
    } msg;
};

} // namespace

void Weapon_UpdateFire(RuntimeWeapon *rw, uint32_t weapon, float dt)
{
    if ((rw->flags26 & 3) != 0) return;
    if (rw->owner == 0) return;
    const uint32_t owner = rw->owner;

    uint8_t *hs = nullptr;        // [esp+0x14] human-state component
    PhysicsActor *actor = nullptr; // [esp+0x18]
    bool trigger = (rw->flags26 & 0x10) != 0 || (rw->flags32 & 0xa) != 0;  // [esp+0x11]

    const float t = rw->refire - dt;
    rw->flags32 &= 0xfb;
    rw->refire = t;
    if (!trigger && 0.0f > t) rw->refire = 0.0f;

    // The owner's inventory: this weapon is the busy one, the temporary one or
    // the one in hand (or the source this one follows), and nothing is busy or
    // switching.
    if (uint8_t *inv = find(g_Store_RuntimeInventory, owner)) {
        if (at<uint32_t>(inv, runtime_inventory::kNetAnimId) != 0) return;
        if (at<uint8_t>(inv, runtime_inventory::kFlags) & 6) return;
        uint32_t busy = at<uint32_t>(inv, runtime_inventory::kBusyWeapon);
        if (busy == 0) busy = at<uint32_t>(inv, runtime_inventory::kObject08);
        if (weapons::held_in_hand(owner, weapon)) {
            // VR (two hands): each of the VR player's in-hand guns fires on its own trigger.
        } else if (busy == 0) {
            const uint32_t primary = at<uint32_t>(inv, runtime_inventory::kPrimary);
            if (primary == 0 || weapon != primary) return;
        } else if (weapon != busy) {
            if (rw->aim_source == 0 || rw->aim_source != busy) return;
        }
    }

    uint8_t *wc = find(g_Store_WeaponComponent, weapon);  // [esp+0x1c]
    if (wc == nullptr) return;
    const float max_aim = rw->player != 0 ? at<float>(wc, weapon_component::kMaxAimAngle)
                                          : at<float>(wc, weapon_component::kMaxAimAngleAi);  // [esp+0x20] (a cosine)

    // Following another weapon's aim point.
    bool follows;  // [esp+0x12]
    if (rw->aim_source != 0 && max_aim > 0.0f) {
        follows = true;
        RuntimeWeapon *src = reinterpret_cast<RuntimeWeapon *>(find(g_Store_RuntimeWeapon, rw->aim_source));
        if (src == nullptr) return;  // the original dereferences null
        const bool dirty = Vec3_NotEqual(src->aim_point, rw->aim_point);
        rw->flags26 = (uint8_t)((rw->flags26 & ~0x20) | (dirty ? 0x20 : 0));
        copy3(rw->aim_point, src->aim_point);
        if ((src->flags26 & 0x10) != 0 || (src->flags32 & 0xa) != 0) trigger = true;
    } else {
        follows = false;
        if (rw->aim_source != 0) return;
    }

    Slot34 slot{};
    bool human = ((at<uint8_t>(wc, weapon_component::kFlags) >> 3) & 1) != 0;  // [esp+0x10]
    if (human) {
        hs = find(g_Store_HumanState, owner);
        PhysicsActor **rec = ComponentStore_Find(reinterpret_cast<void *>(g_CompType_PhysicsActor), owner);
        actor = rec != nullptr ? *rec : nullptr;
        if (actor != nullptr && PhysicsActor_GetKind(actor) != 1) actor = nullptr;
        if (hs == nullptr || actor == nullptr) {
            human = false;
        } else {
            if ((rw->flags26 & 0xc) == 0xc && (rw->flags26 & 0x10) == 0) {
                const uint8_t *mount = find(g_Store_WeaponMount, weapon);
                WeaponLaser_UpdateState(weapon, mount, 0, (rw->flags26 >> 4) & 1, rw->player, 0);
            }
            if (!(0.0f < rw->refire) && !(rw->refire != rw->refire) && (rw->flags32 & 0x30) != 0 &&
                (rw->flags32 & 1) == 0) {
                slot.msg.weapon = weapon;
                slot.msg.kind = 2;
                slot.msg.zero = 0;
                slot.msg.a = g_WeaponFloat_MinusOne::get();
                slot.msg.b = slot.msg.c = slot.msg.d = 0.0f;
                EventQueue28_Post(&slot.msg);
            }
            rw->flags32 &= 0xfd;
        }
    }

    // VR: the owner holds this weapon in a tracked hand.
    const bool barrel = human && weapons::barrel_aim(owner);

    Weapon_UpdateScatter(wc, dt, ((rw->flags26 >> 4) & 1) != 0, owner, rw->player != 0, barrel, weapon);

    const Pose *shot_pose = nullptr;  // [esp+0x30]
    const bool want = (rw->flags26 & 0x20) != 0 || trigger;
    bool can;
    if (human) {
        can = barrel || (at<uint8_t>(hs, human_state::kFlags) & 3) == 2 ||
              (rw->player == 0 && FUN_004e0c90(owner) != 0);
    } else {
        can = max_aim > 0.0f;
    }

    if (want && can) {
        rw->flags26 &= 0xdf;
        Weapon_GetMuzzlePose(wc, &slot.pose, weapon, 0);
        shot_pose = &slot.pose;
        float tmp[3];
        if (barrel) {
            copy3(rw->aim_dir, Pose_Forward(tmp, &slot.pose));
        } else {
            const float d[3] = {rw->aim_point[0] - slot.pose.pos[0], rw->aim_point[1] - slot.pose.pos[1],
                                rw->aim_point[2] - slot.pose.pos[2]};
            copy3(rw->aim_dir, Vector_Normalize(d, tmp));
        }
        if (human) {
            if (!barrel && (rw->flags26 & 0xc) == 8) {
                // Lobbed: the aim's heading, pitched by a fixed -pi/4.
                Pose p;
                Pose_SetIdentity(&p, g_Byte_0179b880::get());
                const float heading = Vec3_Heading(rw->aim_dir);
                Quat_RotateYaw(p.quat, heading);
                Quat_RotatePitch(p.quat, g_Float_HalfPi::get() * g_Float_MinusHalf::get());
                const float fwd[3] = {0.0f, 0.0f, 1.0f};
                float out[3];
                copy3(rw->aim_dir, Pose_RotateVector(&p, fwd, out));
            }
            const float op = at<float>(hs, human_state::kOverridePitch);
            const float oy = at<float>(hs, human_state::kOverrideYaw);
            if (op != 0.0f || oy != 0.0f) {
                if ((at<uint16_t>(hs, human_state::kFlags) & 0x4000) == 0 && !barrel) {
                    float out[3];
                    copy3(rw->aim_dir, Vec3_RotateYaw(rw->aim_dir, out, oy));
                    rw->aim_dir[1] = Float_SinTable(op) + rw->aim_dir[1];
                }
                at<float>(hs, human_state::kOverrideYawOut) = oy;
            }
            // The aim angle for the animation, relative to the owner's aim pivot hardpoint.
            uint8_t *rig = static_cast<uint8_t *>(PhysicsActor_GetRig(actor));
            uint8_t *pose_rec = *reinterpret_cast<uint8_t **>(rig + 0x30);
            const uint32_t rig0 = *reinterpret_cast<uint32_t *>(pose_rec);
            const uint32_t rig8 = *reinterpret_cast<uint32_t *>(rig0 + 8);
            alignas(16) float m[16];
            if (Hardpoint_Find(0xba8ca3a8u, m, rig0, rig, pose_rec, rig8) > 0) {
                float v[3];
                if ((rw->flags26 & 0xc) == 8) {
                    copy3(v, rw->aim_dir);
                } else {
                    v[0] = rw->aim_point[0] - m[12];
                    v[1] = rw->aim_point[1] - m[13];
                    v[2] = rw->aim_point[2] - m[14];
                }
                float a = Vec3_Pitch(v);
                const float lo = -0.7853982f, hi = 0.7853982f;  // 0x00beb3e4 / 0x00beaa08
                if (lo > a) a = lo;
                else if (a > hi) a = hi;
                at<float>(hs, human_state::kAimAngleOut) = a;
            }
        }
    }

    if (!trigger) return;
    if (follows) return;

    const uint8_t *player_rec = nullptr;
    if (rw->player != 0) {
        player_rec = *Relation_GetRecordOrDefault(reinterpret_cast<const void *>(g_Rel_Players), rw->player);
    }
    if ((rw->flags26 & 0xc) == 0xc) {
        const uint8_t *mount = find(g_Store_WeaponMount, weapon);
        // The original passes its [esp+0x18] dword with only the low byte replaced.
        const uint8_t b = player_rec != nullptr && *reinterpret_cast<const uint32_t *>(player_rec + 0x11c) != 0;
        const uint32_t arg = ((uint32_t)(uintptr_t)actor & 0xffffff00u) | b;
        WeaponLaser_UpdateState(weapon, mount, arg, (rw->flags26 >> 4) & 1, rw->player, 1);
        WeaponLaser_UpdatePose(rw, mount, weapon, dt, &slot);
    }

    if (human) {
        float tmp[3];
        const float *fwd = Pose_Forward(tmp, &slot.pose);
        const bool in = rw->aim_dir[2] * fwd[2] + rw->aim_dir[1] * fwd[1] + rw->aim_dir[0] * fwd[0] > max_aim;
        bool ok;
        if (rw->player == 0 && FUN_004e0c90(owner) != 0) {
            ok = in;
        } else {
            ok = in && (barrel || (at<uint8_t>(hs, human_state::kFlags) & human_state::kAimReady) != 0);
        }
        if (!ok) {
            const bool stance2 = (at<uint8_t>(hs, human_state::kFlags) & 3) == 2;
            rw->flags32 = (uint8_t)((rw->flags32 & ~2) | (stance2 ? 2 : 0));
            if (0.0f > rw->refire) rw->refire = 0.0f;
            return;
        }
    }

    if ((rw->flags26 & 0xc) == 0xc) return;

    RuntimeWeapon *fire_rw = rw;
    if (!human && (at<uint16_t>(wc, weapon_component::kFlags) & 0x2000) != 0) {
        uint8_t *sub = find(g_Store_WeaponSubLink, weapon);
        if (sub != nullptr && at<uint32_t>(sub, 4) != at<uint32_t>(sub, 8)) {
            const uint32_t child = FUN_004d54b0(reinterpret_cast<const void *>(g_Rel_RuntimePhysicalLink),
                                                at<uint32_t>(sub, 4), at<uint32_t>(wc, 0x68));
            fire_rw = reinterpret_cast<RuntimeWeapon *>(find(g_Store_RuntimeWeapon, child));
        }
    }
    if (!Weapon_CanFireNow(fire_rw)) return;

    if ((at<uint16_t>(wc, weapon_component::kFlags) & 0x400) != 0) {
        uint8_t *list[16];
        const int n = FUN_00685b90(at<uint32_t>(wc, 4), 0x772b0b2fu, list, 16);
        uint8_t *match = nullptr;
        for (int i = 0; i < n && match == nullptr; i++) {
            if (at<uint32_t>(list[i], 0x18) == at<uint32_t>(wc, 0x38)) match = list[i];
        }
        if (match == nullptr) return;  // the original dereferences null
        if ((at<uint8_t>(match, 0x44) & 2) == 0 || !(at<float>(match, 0x30) >= at<float>(match, 0x2c))) {
            rw->refire = 0.0f;
            return;
        }
    }

    Weapon_FireShot(weapon, rw, wc, shot_pose);
    if ((rw->flags32 & 8) != 0) {
        rw->flags32 &= 0xf7;
        reimpl::Weapon_ReleaseTrigger(weapon, g_WeaponFloat_MinusOne::get(), 0);
    }
    if (human) {
        bool needs_reload = false;
        if (rw->clip == 0) {
            // A magazine left, or infinite ammo (the InfiniteAmmo relation).
            needs_reload = rw->reserve != 0 || Relation_Contains(reinterpret_cast<const void *>(0x00df8b10u), owner) != 0;
        }
        rw->flags32 = (uint8_t)((rw->flags32 & ~0x10) | (needs_reload ? 0x10 : 0));
    }
}

} // namespace mc2vr::reimpl
