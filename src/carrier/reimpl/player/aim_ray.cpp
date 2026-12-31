// Player_UpdateAimRay — see aim_ray.hpp.

#include "reimpl/player/aim_ray.hpp"

#include <cmath>
#include <cstring>

#include "game/camera.hpp"
#include "game/player.hpp"
#include "game/view_context.hpp"
#include "game/weapons.hpp"
#include "vr/satellite_designator.hpp"
#include "vr/weapons.hpp"

namespace mc2vr::reimpl {

using namespace game;

namespace {

constexpr uint32_t kRayType = 0x223f6fdau;
// Physics actor kinds (vtable +0xe0): 1 a human (its stance capsule), 6 building
// physics (BuildingPhysicsActor; parts per piece), docs/reverse_engineering/ai_aim.md.
constexpr int kActorKindHuman = 1, kActorKindBuilding = 6;
constexpr uintptr_t kSlotStride = 0x620, kSlotTable = 0x20, kEntryStride = 0x70;
constexpr uintptr_t kEntryMatrix = 0x10, kEntryNear = 0x50, kEntryFov = 0x58;
constexpr uintptr_t kActorBusy = 0x224;  // u8: no sticky target while set (with aim mode +0x2f4)
constexpr uintptr_t kLockOn = 0x10, kLockTarget = 0xb8;

template <class T>
T &at(uint8_t *p, uintptr_t off)
{
    return *reinterpret_cast<T *>(p + off);
}

void copy3(float *d, const float *s)
{
    d[0] = s[0];
    d[1] = s[1];
    d[2] = s[2];
}

// The record's first dword is the component (or 0).
PhysicsActor *actor_of(uint32_t handle)
{
    PhysicsActor **rec = ComponentStore_Find(reinterpret_cast<void *>(g_CompType_PhysicsActor), handle);
    return rec != nullptr ? *rec : nullptr;
}

// Step 1: last frame's raycast. Returns the hit object (0 = none).
uint32_t collect_query(uint8_t *player, float *out)
{
    uint32_t &query = at<uint32_t>(player, player::kAimQuery);
    if (query == 0) return 0;
    uint8_t *sys = g_RaycastSystem::get();
    if (sys[kRaycastOff] != 0) return 0;
    uint32_t seq = ((query >> 16) + 1) & 0x8000ffffu;
    if ((int32_t)seq < 0) seq = ((seq - 1) | 0xffff0000u) + 1;
    if (seq != *reinterpret_cast<const uint16_t *>(sys + kRaycastSeq)) return 0;

    alignas(16) uint8_t result[0x80];
    static_assert(sizeof result >= raycast_result::kSize);
    RaycastResult_Init(result);
    sys = g_RaycastSystem::get();
    if (sys[kRaycastOff] != 0) return 0;
    if (!Raycast_GetResult(query, sys, result)) return 0;

    const uint32_t hit = at<uint32_t>(result, raycast_result::kObject);
    if (hit == 0) {
        if (out != nullptr) copy3(out, reinterpret_cast<const float *>(result + raycast_result::kEnd));
        return 0;
    }
    if (out != nullptr) copy3(out, reinterpret_cast<const float *>(result + raycast_result::kHitPos));
    uint32_t &human = at<uint32_t>(player, player::kAimHuman);
    human = 0;
    FUN_00638610();
    const uint8_t *owner = PoseStore_GetOwnerObject(hit);
    PhysicsActor *actor = actor_of(hit);
    if (actor == nullptr || PhysicsActor_GetKind(actor) != kActorKindBuilding || owner == nullptr) return hit;
    void *part = PhysicsActor_FindPart(actor, at<uint32_t>(result, raycast_result::kPart));
    if (part == nullptr) return hit;
    const uint8_t *rec = Raycast_GetHitBodyRecord(result + raycast_result::kKey, part);
    human = rec != nullptr ? FUN_00690c90(*reinterpret_cast<const uint32_t *>(rec + 0x20), owner) : 0;
    return hit;
}

// The object the character rides in, else the character (the raycast's ignore).
uint32_t ray_ignore(uint32_t human)
{
    const int idx =
        PoseStore_HandleToSlot(reinterpret_cast<const void *>(g_Rel_RuntimePhysicalLink_ChildTable), -1, human);
    uint32_t ride = 0;
    if (idx >= 0) ride = g_Rel_RuntimePhysicalLink_Parents::get()[g_Rel_RuntimePhysicalLink_ChildSlots::get()[idx]];
    return ride != 0 ? ride : human;
}

}  // namespace

void Player_UpdateAimRay(uint8_t *player, float *out, float dt)
{
    uint32_t target = collect_query(player, out);  // [esp+0x18]
    uint32_t &query = at<uint32_t>(player, player::kAimQuery);
    if (query != 0) query = 0;

    const bool sat_use_slot1 =
        (player == Player_GetByIndex(0)) && satellite_designator::slot1_entry_ready();

    // The player's camera-table slot.
    int slot;
    if (sat_use_slot1) {
        slot = satellite_designator::kCameraSlot;
    } else if (at<uint8_t>(player, player::kOwnView) != 0) {
        slot = at<int32_t>(player, player::kViewIndex) + 3;
    } else {
        slot = (at<int32_t>(player, player::kPadIndex) >= 0 ? 1 : 0) * 2 - 1;
        if (slot <= 0) {
            at<uint32_t>(player, player::kAimTarget) = 0;
            return;
        }
        slot -= 1;
    }
    if (slot < 0) {
        at<uint32_t>(player, player::kAimTarget) = 0;
        return;
    }
    uint8_t *const slot_rec = g_pCameraManager::get() + slot * kSlotStride + kSlotTable;
    uint8_t *const entry = slot_rec + at<int32_t>(slot_rec, 0) * kEntryStride;
    alignas(16) float m[16];  // rows: right, up, forward, position
    Matrix_Copy3x4(reinterpret_cast<const float *>(entry + kEntryMatrix), m);

    // The reticle through the near plane.
    const float zoom = at<float>(player, player::kZoom);
    const float fov = at<float>(entry, kEntryFov) * 0.375f;
    const uint32_t a = (uint32_t)(int32_t)((8192.0f / g_TwoPi::get()) * fov * zoom + 0.5f);
    const float cos_neg = -0.0f - g_SineTable::at((a - 0x800u) & 0x1fffu);
    const float near_z = at<float>(entry, kEntryNear);
    const float k = ((1.0f / zoom) / cos_neg) * g_SineTable::at(a & 0x1fffu);
    const float off = at<float>(player, player::kReticleOffset) * near_z * k;
    float angle = 0.0f;
    if (near_z != 0.0f || off != 0.0f) angle = (float)std::atan2((double)off, (double)near_z);
    at<float>(player, player::kReticleAngle) = angle;

    float *const origin = &at<float>(player, player::kAimOrigin);
    float *const dir = &at<float>(player, player::kAimDir);
    const uint32_t human = at<uint32_t>(player, player::kHuman);
    const uint32_t ignore = ray_ignore(human);

    float vr_origin[3], vr_dir[3];
    if (sat_use_slot1) {
        // VR satellite designator: cast straight from slot 1's CamPda matrix
        // (origin m[12..14] along forward m[8..10]), skipping gun barrel aim.
        copy3(origin, &m[12]);
        copy3(dir, &m[8]);
        float tmp[3];
        copy3(dir, Vector_Normalize(dir, tmp));
    } else if (weapons::aim_ray(player, ignore != human, vr_origin, vr_dir)) {
        // VR: the active gun's muzzle along its barrel (already unit length).
        copy3(origin, vr_origin);
        copy3(dir, vr_dir);
    } else {
        float p[3];
        uint8_t *const lock = at<uint8_t *>(player, player::kAimLock);
        if (lock != nullptr && lock[kLockOn] != 0 && at<uint32_t>(lock, kLockTarget) != 0) {
            alignas(16) float buf[4];
            copy3(p, PlayerAimLock_GetPoint(player, lock, buf));
        } else {
            for (int i = 0; i < 3; i++) p[i] = (m[12 + i] + m[8 + i] * near_z) + m[4 + i] * off;
        }
        copy3(origin, &m[12]);
        dir[0] = p[0] - origin[0];
        dir[1] = p[1] - origin[1];
        dir[2] = p[2] - m[14];
        float tmp[3];
        copy3(dir, Vector_Normalize(dir, tmp));
    }

    float end[3];  // 200 m along the ray
    for (int i = 0; i < 3; i++) end[i] = dir[i] * 200.0f + origin[i];

    float dist = 0.0f;
    alignas(16) float start[4];
    Player_AimRayStart(ignore, player, start, &dist);
    query = Raycast_Issue(g_RaycastSystem::get(), start, end, 0, kRayType, ignore, 1, 0);
    // Player_ScanAimTarget projects through slot 0's eye camera; skip it while
    // satellite targeting uses slot 1 so player+0x11c tracks the satellite ray.
    const uint32_t scanned = sat_use_slot1 ? 0u : Player_ScanAimTarget(player, dist);
    if (scanned != 0) {
        if (scanned != target) at<uint32_t>(player, player::kAimHuman) = 0;
        target = scanned;
    }
    weapons::on_aim_ray(player, out);

    // The sticky target.
    uint32_t &sticky = at<uint32_t>(player, player::kStickyTarget);
    float &sticky_time = at<float>(player, player::kStickyTime);
    sticky_time = sticky_time - dt;
    if (sticky_time <= 0.0f) {  // comiss/jb: NaN keeps it
        sticky = 0;
        sticky_time = 0.0f;
    }
    if (target != 0 || sticky != 0) {
        uint32_t keep = 0;
        if (at<uint32_t>(player, player::kNoSticky) != 0) {
            sticky_time = 0.0f;
        } else {
            void *const rec = ComponentStore_FindData(reinterpret_cast<const void *>(g_Store_017bd848), human);
            PhysicsActor *actor = nullptr;
            bool ok = rec != nullptr && *reinterpret_cast<const uint32_t *>(rec) != 0;
            if (ok) {
                PhysicsActor **arec = ComponentStore_Find(reinterpret_cast<void *>(g_CompType_PhysicsActor), human);
                ok = arec != nullptr && (actor = *arec) != nullptr && PhysicsActor_GetKind(actor) == kActorKindHuman &&
                     actor->aim_mode == 0 && reinterpret_cast<const uint8_t *>(actor)[kActorBusy] == 0;
            }
            if (!ok) {
                sticky_time = 0.0f;
            } else if (target != 0 && Player_ValidateAimTarget(player, target, rec)) {
                sticky_time = g_StickyTargetTime::get();
                keep = target;
            } else {
                if (sticky != 0 && !Player_ValidateAimTarget(player, sticky, rec)) {
                    sticky = 0;
                    sticky_time = 0.0f;
                }
                at<uint32_t>(player, player::kAimTarget) = target;
                return;
            }
        }
        sticky = keep;
    }
    at<uint32_t>(player, player::kAimTarget) = target;
}

} // namespace mc2vr::reimpl
