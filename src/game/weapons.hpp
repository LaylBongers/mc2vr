// Weapons, inventory and hardpoints (docs/reverse_engineering/weapon_inventory.md,
// weapon_attachment.md, weapon_fire.md): component stores, field offsets and
// the original functions the carrier calls. Layouts from static RE
// (2026-12-22); per-address detail on the Ghidra plates.
#pragma once

#include <cstddef>
#include <cstdint>

#include "game/camera.hpp"
#include "game/function.hpp"
#include "game/global.hpp"

namespace mc2vr::game {

// ComponentStore_Find(store, handle) -> the component's data record, or null
// (the same function as camera.hpp's typed declaration; data components keep
// their fields inline in the record). Template components (Equipment,
// WeaponProjectileBase, the weapon component) resolve from an instance handle.
inline constexpr Function<uint8_t *(const void *store, uint32_t handle)> ComponentStore_FindData{
    "ComponentStore_Find", 0x00587d80u, {ECX, EAX}};

inline constexpr uintptr_t g_Store_RuntimeInventory = 0x017be3d8u;      // per human
inline constexpr uintptr_t g_Store_RuntimeWeapon = 0x017bdc08u;         // per weapon object
inline constexpr uintptr_t g_Store_WeaponComponent = 0x017bdc58u;       // "RuntimeWeaponProjectile"; Weapon_Fire's param_3
inline constexpr uintptr_t g_Store_Equipment = 0x017bbdb8u;             // template
inline constexpr uintptr_t g_Store_WeaponProjectileBase = 0x017bb778u;  // template
inline constexpr uintptr_t g_Store_HumanState = 0x017be9c8u;            // per human: stance, aim-ready, aim mode
inline constexpr uintptr_t g_Store_SceneObject = 0x017bf2d8u;           // per object instance

namespace runtime_inventory {
inline constexpr uintptr_t kPrimary = 0x00;           // u32 handle: the gun in hand
inline constexpr uintptr_t kSecondary = 0x04;         // u32 handle: explosives category in hand
inline constexpr uintptr_t kObject08 = 0x08;          // u32 handle (role not read)
inline constexpr uintptr_t kPrevPrimary = 0x0c;       // u32 handle: holstered / previous primary
inline constexpr uintptr_t kPrevSecondary = 0x10;     // u32 handle
inline constexpr uintptr_t kPrevTempSecondary = 0x14; // u32 handle
inline constexpr uintptr_t kPendingPickup = 0x18;     // u32 handle
inline constexpr uintptr_t kBusyWeapon = 0x20;        // u32 handle
inline constexpr uintptr_t kNetAnimId = 0x24;         // u32
inline constexpr uintptr_t kFlags = 0x2c;             // u8: 2 holster then draw, 4 switching, 8 locked
}  // namespace runtime_inventory

namespace runtime_weapon {
inline constexpr uintptr_t kAimPoint = 0x00;  // vec3
inline constexpr uintptr_t kAimDir = 0x0c;    // vec3
inline constexpr uintptr_t kOwner = 0x18;     // u32 handle
inline constexpr uintptr_t kOwnerEntry = 0x1c;
inline constexpr uintptr_t kReserve = 0x24;   // u16
inline constexpr uintptr_t kFlags26 = 0x26;   // u16: &3 class (0 gun, 1 thrown, 2 placed), 0x10 trigger held, 0x20 aim point dirty
inline constexpr uintptr_t kRefire = 0x2c;    // float timer
inline constexpr uintptr_t kClip = 0x30;      // u16
inline constexpr uintptr_t kFlags32 = 0x32;   // u16: 1 reloading, 2 waiting for aim, 4/8 min-shot / release-after-shot
}  // namespace runtime_weapon

namespace weapon_component {
inline constexpr uintptr_t kMuzzleHash = 0x34;   // u32 hardpoint hash
inline constexpr uintptr_t kRefirePeriod = 0x3c; // float
inline constexpr uintptr_t kMaxAimAngle = 0x40;  // float (player)
inline constexpr uintptr_t kMaxAimAngleAi = 0x44;
inline constexpr uintptr_t kScatter = 0x48;      // float, current
inline constexpr uintptr_t kFlags = 0x50;        // u32
}  // namespace weapon_component

namespace equipment {
inline constexpr uintptr_t kType = 0x00;            // u32: 0 primary, 1 secondary
inline constexpr uintptr_t kClass = 0x04;           // u32 hashed name
inline constexpr uintptr_t kLocalHardpoint = 0x0c;  // u32 hash, on the weapon: the grip
inline constexpr uintptr_t kRemoteHardpoint = 0x10; // u32 hash, on the human: the hand
inline constexpr uintptr_t kOffhandLocal = 0x14;    // u32 hash: the weapon's second-hand grip
inline constexpr uintptr_t kOffhandRemote = 0x18;   // u32 hash
inline constexpr uintptr_t kDualWield = 0x1c;       // u8
}  // namespace equipment

namespace weapon_projectile_base {
inline constexpr uintptr_t kAmmoTemplate = 0x08;    // u32 GUID: the "same type" key
inline constexpr uintptr_t kMaxClip = 0x1c;         // u16
inline constexpr uintptr_t kMaxReserve = 0x1e;      // s16
inline constexpr uintptr_t kFireFromReticle = 0x20;
}  // namespace weapon_projectile_base

namespace human_state {
inline constexpr uintptr_t kOverridePitch = 0x28;  // float: its sine is added to the aim direction's y
inline constexpr uintptr_t kOverrideYaw = 0x2c;    // float: rotates the aim direction about Y
inline constexpr uintptr_t kFlags = 0x3c;          // u16: bits 0-1 stance, 0x20 aim-ready, 0x4000 override off
inline constexpr uintptr_t kAimMode = 0x3e;        // u8 bit 0
inline constexpr uint16_t kAimReady = 0x20;
}  // namespace human_state

namespace scene_object {
inline constexpr uintptr_t kTemplate = 0x14;   // u32 handle (Handle_GetParent)
inline constexpr uintptr_t kFlags1a = 0x1a;    // u8: bit 2 set on dropped / script-spawned objects
}  // namespace scene_object

// The per-weapon runtime record (RuntimeWeapon store, 0x34 bytes).
struct RuntimeWeapon {
    float aim_point[3];   // +0x00
    float aim_dir[3];     // +0x0c
    uint32_t owner;       // +0x18 human handle
    uint32_t player;      // +0x1c nonzero: player-controlled (selects MaxAimAngle; Weapon_UpdateFire's player branch)
    uint32_t x20;
    uint16_t reserve;     // +0x24
    uint8_t flags26;      // +0x26: &3 class (0 gun), &0xc mode (8 lobbed, 0xc mounted), 0x10 trigger held, 0x20 aim point dirty
    uint8_t x27;
    uint32_t aim_source;  // +0x28 another weapon whose aim point this one follows (0 = none)
    float refire;         // +0x2c timer
    uint16_t clip;        // +0x30
    uint8_t flags32;      // +0x32: 1 reloading, 2 waiting for aim, 8 release after shot, 0x10 needs reload
    uint8_t x33;
};
static_assert(sizeof(RuntimeWeapon) == 0x34 && offsetof(RuntimeWeapon, owner) == 0x18 &&
              offsetof(RuntimeWeapon, reserve) == 0x24 && offsetof(RuntimeWeapon, aim_source) == 0x28 &&
              offsetof(RuntimeWeapon, clip) == 0x30);

namespace human_state {
inline constexpr uintptr_t kAimAngleOut = 0x1c;    // float: Weapon_UpdateFire's clamped (+-pi/4) aim angle for the animation
inline constexpr uintptr_t kOverrideYawOut = 0x24; // float: copy of the override yaw (+0x2c)
}  // namespace human_state

inline constexpr uintptr_t g_Store_WeaponMount = 0x017be798u;    // used by the mounted (&0xc == 0xc) mode
inline constexpr uintptr_t g_Store_WeaponSubLink = 0x017bdca8u;  // the linked sub-weapon range (+4 / +8)
inline constexpr uintptr_t g_Rel_RuntimePhysicalLink = 0x00df8110u;

// Weapon_UpdateFire: per weapon per frame, __stdcall(rw, weapon, dt), ret 0xc
// (reimplemented: reimpl/weapons/weapon_update_fire.hpp).
inline constexpr Function<void(RuntimeWeapon *rw, uint32_t weapon, float dt)> Weapon_UpdateFire{
    "Weapon_UpdateFire", 0x0051a880u, {STK, STK, STK}, Pops{12}};

// Its callees.
inline constexpr Function<bool(const float *a, const float *b)> Vec3_NotEqual{"Vec3_NotEqual", 0x004100a0u, {ECX, EDX}};
inline constexpr Function<int(uint32_t owner)> FUN_004e0c90{"FUN_004e0c90", 0x004e0c90u, {EAX}};
inline constexpr Function<void(uint32_t weapon, const void *mount, uint32_t flag, uint32_t trigger, uint32_t player,
                               uint32_t mode)>
    FUN_00628890{"FUN_00628890", 0x00628890u, {EAX, STK, STK, STK, STK, STK}};
inline constexpr Function<void(RuntimeWeapon *rw, const void *mount, uint32_t weapon, float dt, void *out)> FUN_00628750{
    "FUN_00628750", 0x00628750u, {EAX, STK, STK, STK, STK}};
inline constexpr Function<void(void *msg)> FUN_00520db0{"FUN_00520db0", 0x00520db0u, {ECX}};
inline constexpr Function<void(Pose *pose, uint32_t unused)> Pose_SetIdentity{"Pose_SetIdentity", 0x0042c280u, {EAX, STK}};
inline constexpr Function<float(const float *v)> Vec3_Heading{"Vec3_Heading", 0x00823f30u, {EAX}, RET_XMM0};
inline constexpr Function<void(float *quat, float angle)> Quat_RotateYaw{"Quat_RotateYaw", 0x00823c30u, {EAX, STK}};
inline constexpr Function<void(float *quat, float angle)> Quat_RotatePitch{"Quat_RotatePitch", 0x00823ad0u, {EAX, STK}};
inline constexpr Function<float *(const Pose *pose, const float *v, float *out)> Pose_RotateVector{
    "Pose_RotateVector", 0x00825170u, {EAX, STK, ESI}};
inline constexpr Function<float *(const float *v, float *out, float angle)> Vec3_RotateYaw{
    "Vec3_RotateYaw", 0x0040df20u, {ECX, EAX, STK}};
inline constexpr Function<float(float angle)> Float_SinTable{"Float_SinTable", 0x0041fc10u, {STK}, RET_XMM0};
inline constexpr Function<float(const float *v)> Vec3_Pitch{"Vec3_Pitch", 0x00823f80u, {EDI}, RET_XMM0};
inline constexpr Function<float *(float *out, const Pose *pose)> Pose_Forward{"Pose_Forward", 0x00824be0u, {EAX, ECX}};
inline constexpr Function<float *(const float *in, float *out)> Vector_Normalize{"Vector_Normalize", 0x00401630u, {EDI, ESI}};
inline constexpr Function<void *(void *actor)> PhysicsActor_GetRig{"PhysicsActor_GetRig", 0x00521470u, {EAX}};
inline constexpr Function<int(uint32_t hash, float *out, uint32_t a2, const void *a3, const void *a4, uint32_t a5)>
    Hardpoint_Find{"Hardpoint_Find", 0x00688710u, {EAX, STK, STK, STK, STK, STK}};
inline constexpr Function<uint8_t **(const void *rel, uint32_t handle)> FUN_00423f00{
    "FUN_00423f00", 0x00423f00u, {ESI, EAX}};
inline constexpr Function<uint32_t(const void *rel, uint32_t key, uint32_t arg)> FUN_004d54b0{
    "FUN_004d54b0", 0x004d54b0u, {EAX, EDI, STK}};
inline constexpr Function<int(uint32_t handle, uint32_t type, uint8_t **out, int max)> FUN_00685b90{
    "FUN_00685b90", 0x00685b90u, {EAX, STK, STK, STK}};
inline constexpr Function<int(const void *rel, uint32_t owner)> Relation_Contains{"Relation_Contains", 0x00521010u, {ESI, EAX}};
inline constexpr Function<bool(RuntimeWeapon *rw)> Weapon_CanFireNow{"Weapon_CanFireNow", 0x0051a850u, {EAX}};
inline constexpr Function<bool(uint32_t weapon, RuntimeWeapon *rw, const uint8_t *wcomp, const Pose *pose)>
    Weapon_FireShot{"Weapon_FireShot", 0x0051f020u, {STK, STK, STK, STK}};
inline constexpr Function<void(uint32_t weapon, float a, uint32_t b)> Weapon_ReleaseTrigger{
    "Weapon_ReleaseTrigger", 0x0051e0e0u, {STK, STK, STK}};
inline constexpr Function<void(const uint8_t *wcomp, Pose *out, uint32_t weapon, uint32_t hash)> Weapon_GetMuzzlePose{
    "Weapon_GetMuzzlePose", 0x0051a5e0u, {EAX, STK, STK, STK}};
inline constexpr Function<void(const uint8_t *wcomp, float dt, uint32_t trigger, uint32_t owner, uint32_t player)>
    Weapon_UpdateScatter{"Weapon_UpdateScatter", 0x0051a700u, {EDI, STK, STK, STK, STK}};

using g_WeaponFloat_MinusOne = Global<float, 0x00dfcb5cu>;  // -1.0 (passed by Weapon_UpdateFire)
using g_Float_HalfPi = Global<float, 0x00df4794u>;
using g_Float_MinusHalf = Global<float, 0x00dfcca4u>;
using g_Byte_0179b880 = Global<uint8_t, 0x0179b880u>;

inline constexpr uintptr_t g_Rel_RuntimeEquipmentLink = 0x00df8510u;

// Ownership operations (weapon_inventory.md).
// Adds a weapon object to a human: owner, physics off, an EquipmentLink record (holstered).
inline constexpr Function<void(uint32_t weapon, uint32_t human)> Inventory_AddWeapon{
    "Inventory_AddWeapon", 0x00527530u, {EAX, STK}};
// Makes an owned weapon the one in hand (link = its EquipmentLink record).
inline constexpr Function<void(uint32_t human, uint32_t weapon, void *link)> Inventory_EquipWeapon{
    "Inventory_EquipWeapon", 0x0052a490u, {STK, STK, STK}};
// Detaches and drops a weapon into the world (physics on, a (0, 2, 0) impulse, SceneObject +0x1a |= 2).
inline constexpr Function<void(uint32_t human, uint32_t weapon)> Inventory_DropWeapon{
    "Inventory_DropWeapon", 0x00528330u, {STK, STK}};
// The relation's record for (parent, child), or null.
inline constexpr Function<void *(const void *rel, uint32_t child, uint32_t parent)> Relation_FindRecord{
    "Relation_FindRecord", 0x006493d0u, {EAX, ECX, STK}};
// Clears SceneObject +0x1a bit 0x02 (the dynamic-object sweep's mark) on the object and its link children.
inline constexpr Function<void(uint32_t handle)> SceneObject_ClearDynamicFlagTree{
    "SceneObject_ClearDynamicFlagTree", 0x004bc010u, {STK}};
// Queues an unparented object (and so its attached children) for this frame's attachment pass.
inline constexpr Function<void(const Pose *pose, uint32_t handle)> AttachSys_QueueRoot{
    "AttachSys_QueueRoot", 0x004fc4d0u, {EAX, STK}};

// A hardpoint's world matrix (4x4, row vectors, translation at +0x30) of the
// object behind handle (EAX); hash on the stack (caller pops); out in EDI.
// Returns the match count (>= 1 found). File-level VM stub behind a plaintext
// thunk (callable).
inline constexpr Function<int(uint32_t handle, uint32_t hash, float *out)> Object_GetHardpointWorldMatrix{
    "Object_GetHardpointWorldMatrix", 0x00688640u, {EAX, STK, EDI}};

// A hardpoint's matrix in the object's own space: cdecl (hash, handle), out in
// ESI; nonzero on success. File-level VM stub behind a plaintext thunk.
inline constexpr Function<int(uint32_t hash, uint32_t handle, float *out)> Object_GetHardpointLocalMatrix{
    "Object_GetHardpointLocalMatrix", 0x006886c0u, {STK, STK, ESI}};

}  // namespace mc2vr::game
