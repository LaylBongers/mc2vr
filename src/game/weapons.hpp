// Weapons, inventory and hardpoints (docs/reverse_engineering/weapon_inventory.md,
// weapon_attachment.md, weapon_fire.md): component stores, field offsets and
// the original functions the carrier calls. Layouts from static RE
// (2026-12-22); per-address detail on the Ghidra plates.
#pragma once

#include <windows.h>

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
inline constexpr uintptr_t g_Store_DisplayName = 0x017bc768u;           // record +0: the name's localization hash

namespace runtime_inventory {
inline constexpr uintptr_t kPrimary = 0x00;           // u32 handle: the gun in hand
inline constexpr uintptr_t kSecondary = 0x04;         // u32 handle: explosives category in hand
inline constexpr uintptr_t kObject08 = 0x08;          // u32 handle (role not read)
inline constexpr uintptr_t kPrevPrimary = 0x0c;       // u32 handle: holstered / previous primary
inline constexpr uintptr_t kPrevSecondary = 0x10;     // u32 handle
inline constexpr uintptr_t kPrevTempSecondary = 0x14; // u32 handle
inline constexpr uintptr_t kPendingPickup = 0x18;     // u32 handle
inline constexpr uintptr_t kHeldProjectile = 0x1c;    // u32 handle: the thrown projectile held in hand (Inventory_SpawnHeldProjectile)
inline constexpr uintptr_t kBusyWeapon = 0x20;        // u32 handle
inline constexpr uintptr_t kNetAnimId = 0x24;         // u32
inline constexpr uintptr_t kVisibilityMode = 0x28;    // u32: Inventory_SetWeaponVisibility's last mode (0, 1, 2)
inline constexpr uintptr_t kFlags = 0x2c;             // u8: 2 holster then draw, 4 switching, 8 locked
}  // namespace runtime_inventory

namespace runtime_weapon {
inline constexpr uintptr_t kAimPoint = 0x00;  // vec3
inline constexpr uintptr_t kAimDir = 0x0c;    // vec3
inline constexpr uintptr_t kOwner = 0x18;     // u32 handle
inline constexpr uintptr_t kOwnerEntry = 0x1c;
inline constexpr uintptr_t kReserve = 0x24;   // u16
inline constexpr uintptr_t kFlags26 = 0x26;   // u16: &3 class (WeaponClass), 0x10 trigger held, 0x20 aim point dirty
inline constexpr uintptr_t kRefire = 0x2c;    // float timer
inline constexpr uintptr_t kClip = 0x30;      // u16
inline constexpr uintptr_t kFlags32 = 0x32;   // u16: 1 reloading, 2 waiting for aim, 4/8 min-shot / release-after-shot
// Thrown (class 1) weapons reuse +0x20 / +0x28 / +0x2c (explosives.md):
inline constexpr uintptr_t kLastProjectile = 0x20;  // u32 handle: the projectile its last release launched
inline constexpr uintptr_t kThrowSpeed = 0x28;      // float: the release speed (Weapon_ReleaseTrigger's a; < 0 = a drop)
inline constexpr uintptr_t kThrowState = 0x2c;      // u8: 1 the throw animation started (Weapon_BeginThrowAnim), 2 a projectile spawned in hand
}  // namespace runtime_weapon

namespace weapon_component {
inline constexpr uintptr_t kMuzzleHash = 0x34;   // u32 hardpoint hash
inline constexpr uintptr_t kRefirePeriod = 0x3c; // float
inline constexpr uintptr_t kMaxAimAngle = 0x40;  // float (player)
inline constexpr uintptr_t kMaxAimAngleAi = 0x44;
inline constexpr uintptr_t kScatter = 0x48;      // float, current
inline constexpr uintptr_t kFlags = 0x50;        // u32
// Cached lookup of the weapon's WeaponScatter record: refreshed through
// ComponentStore_Find(store, handle) whenever the store's generation (+0x48)
// differs from the cached one (Weapon_UpdateScatter, getter 0x0052f380).
inline constexpr uintptr_t kScatterStore = 0x10;      // -> component store
inline constexpr uintptr_t kScatterHandle = 0x14;     // u32
inline constexpr uintptr_t kScatterGeneration = 0x18; // u32, the store's +0x48 when cached
inline constexpr uintptr_t kScatterRecord = 0x1c;     // -> WeaponScatter record or null
inline constexpr uintptr_t kStoreGeneration = 0x48;   // on the store
}  // namespace weapon_component

// The WeaponScatter component record (TDB schema, docs/reverse_engineering/tdb_format.md),
// degrees.
namespace weapon_scatter {
inline constexpr uintptr_t kLowSkillScatter = 0x00;
inline constexpr uintptr_t kCenterBias = 0x04;
inline constexpr uintptr_t kAimModeMin = 0x08;
inline constexpr uintptr_t kAimModeMax = 0x0c;
inline constexpr uintptr_t kMin = 0x10;
inline constexpr uintptr_t kMax = 0x14;
inline constexpr uintptr_t kPerShot = 0x18;  // added per bullet; also the recovery rate
}  // namespace weapon_scatter

namespace equipment {
inline constexpr uintptr_t kType = 0x00;            // u32: 0 primary, 1 secondary
inline constexpr uintptr_t kClass = 0x04;           // u32 hashed name
inline constexpr uintptr_t kLocalHardpoint = 0x0c;  // u32 hash, on the weapon: the grip
inline constexpr uintptr_t kRemoteHardpoint = 0x10; // u32 hash, on the human: the hand
inline constexpr uintptr_t kOffhandLocal = 0x14;    // u32 hash: the weapon's second-hand grip
inline constexpr uintptr_t kOffhandRemote = 0x18;   // u32 hash
inline constexpr uintptr_t kDualWield = 0x1c;       // u8
}  // namespace equipment

// The human skeleton's hand hardpoints (weapon_attachment.md): the right palm
// helper F450ED0D = bone 83 (every gun's EquipRemote seen live), the left palm
// helper FA761573 = bone 61 (the guns' Offhand Remote). In the reference pose
// bone 61's frame is the mirror image of bone 83's across the body's centre
// plane (R61 = S R83 S, S = diag(-1, 1, 1)).
namespace human_hardpoint {
inline constexpr uint32_t kLeftPalm = 0xFA761573u;
inline constexpr uint32_t kRightPalm = 0xF450ED0Du;
}  // namespace human_hardpoint

namespace weapon_projectile_base {
inline constexpr uintptr_t kAmmoTemplate = 0x08;    // u32 GUID: the "same type" key
inline constexpr uintptr_t kMaxClip = 0x1c;         // u16
inline constexpr uintptr_t kMaxReserve = 0x1e;      // s16
inline constexpr uintptr_t kFireFromReticle = 0x20;
inline constexpr uintptr_t kAmmoScale = 0x26;       // s8: the HUD's ammo multiplier (AmmoState +0x44)
inline constexpr uintptr_t kReserveBias = 0x27;     // s8: the HUD's clip size is kMaxClip while kMaxReserve + it > 0, else kMaxReserve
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
// The weapon class, RuntimeWeapon +0x26 & 3: which branch the trigger, fire
// and release code takes (explosives.md).
enum class WeaponClass : uint8_t {
    kGun = 0,      // clip and reserve (WeaponComponent)
    kThrown = 1,   // a stack of thrown projectiles (WeaponThrown: grenades, C4, mines, designators)
    kTrigger = 2,  // sets off thrown projectiles by TriggerName (WeaponTrigger: the C4 detonator)
};
inline WeaponClass weapon_class(const RuntimeWeapon &rw) { return static_cast<WeaponClass>(rw.flags26 & 3); }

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
    WeaponLaser_UpdateState{"WeaponLaser_UpdateState", 0x00628890u, {EAX, STK, STK, STK, STK, STK}};
inline constexpr Function<void(RuntimeWeapon *rw, const void *mount, uint32_t weapon, float dt, void *out)> WeaponLaser_UpdatePose{
    "WeaponLaser_UpdatePose", 0x00628750u, {EAX, STK, STK, STK, STK}};
inline constexpr Function<void(void *msg)> EventQueue28_Post{"EventQueue28_Post", 0x00520db0u, {ECX}};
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
inline constexpr Function<uint8_t **(const void *rel, uint32_t handle)> Relation_GetRecordOrDefault{
    "Relation_GetRecordOrDefault", 0x00423f00u, {ESI, EAX}};
inline constexpr Function<uint32_t(const void *rel, uint32_t key, uint32_t arg)> FUN_004d54b0{
    "FUN_004d54b0", 0x004d54b0u, {EAX, EDI, STK}};
inline constexpr Function<int(uint32_t handle, uint32_t type, uint8_t **out, int max)> FUN_00685b90{
    "FUN_00685b90", 0x00685b90u, {EAX, STK, STK, STK}};
inline constexpr Function<int(const void *rel, uint32_t owner)> Relation_Contains{"Relation_Contains", 0x00521010u, {ESI, EAX}};
inline constexpr Function<bool(RuntimeWeapon *rw)> Weapon_CanFireNow{"Weapon_CanFireNow", 0x0051a850u, {EAX}};
inline constexpr Function<bool(uint32_t weapon, RuntimeWeapon *rw, const uint8_t *wcomp, const Pose *pose)>
    Weapon_FireShot{"Weapon_FireShot", 0x0051f020u, {STK, STK, STK, STK}};
// Releases a weapon's trigger: cdecl(weapon, a, b) -> AL (a: thrown weapons'
// release value, stored at their +0x28; b: passed to Weapon_BeginThrowAnim). Plaintext
// 0x0051e0e0..0x0051e27c; reimplemented (reimpl/weapons/weapon_trigger.hpp).
inline constexpr Function<bool(uint32_t weapon, float a, uint32_t b)> Weapon_ReleaseTrigger{
    "Weapon_ReleaseTrigger", 0x0051e0e0u, {STK, STK, STK}};
// Returns 0 (out untouched) when the weapon has no weapon component.
inline constexpr Function<int(const uint8_t *wcomp, Pose *out, uint32_t weapon, uint32_t hash)> Weapon_GetMuzzlePose{
    "Weapon_GetMuzzlePose", 0x0051a5e0u, {EAX, STK, STK, STK}};
// Weapon_UpdateScatter (0x0051a700): reimplemented, no entry (reimpl/weapons/weapon_scatter.hpp).

// ---- trigger, reload, dry fire (weapon_fire.md: "Controller RT block", "One
// busy weapon per inventory"); conventions from the controller's RT block
// 0x0069d845-0x0069daa8 and the bodies.

// Pulls a weapon's trigger: cdecl(weapon, bAlt) -> AL. The thunk `jmp [slot]`
// is lazily patched to native 0x024e6a10 (in .securom). Reimplemented without
// an entry for guns (reimpl/weapons/weapon_trigger.hpp: the VR trigger module
// calls ours); thrown and placed weapons go to the original.
inline constexpr Function<bool(uint32_t weapon, uint32_t alt)> Weapon_PullTrigger{
    "Weapon_PullTrigger", 0x0051df70u, {STK, STK}};
// The weapon can fire: cdecl(weapon) -> AL. Plaintext 0x0051e2d0..0x0051e3e1
// (one inline gate 0x004e0ffa loads the sub-weapon store from the runtime
// slot 0x024db1dc); reimplemented (reimpl/weapons/weapon_trigger.hpp).
inline constexpr Function<bool(uint32_t weapon)> Weapon_CanFire{"Weapon_CanFire", 0x0051e2d0u, {STK}};
// Its callees and data. Weapon_CanFire's gate loads g_Store_WeaponSubLink from
// the slot 0x024db1dc (file value 0x017bdca8); Weapon_PullTrigger's native body
// loads g_Store_RuntimeInventory from the slot 0x024ddbc8 (file value 0, filled
// lazily by SecuROM: never read such a slot from our code, use the store).
// Index of a child handle in g_Rel_RuntimePhysicalLink_ChildTable (ESI),
// EAX = -1, stack handle; < 0 = none. Parent handle is then
// g_Rel_RuntimePhysicalLink_Parents[g_Rel_RuntimePhysicalLink_ChildSlots[index]].
inline constexpr Function<int(const void *table, int32_t start, uint32_t handle)> PoseStore_HandleToSlot{
    "PoseStore_HandleToSlot", 0x00648d10u, {ESI, EAX, STK}};
inline constexpr uintptr_t g_Rel_RuntimePhysicalLink_ChildTable = 0x00df8160u;
using g_Rel_RuntimePhysicalLink_Parents = Global<const uint32_t *, 0x00df8154u>;    // parent handles, by row
using g_Rel_RuntimePhysicalLink_ChildSlots = Global<const int32_t *, 0x00df8174u>;  // row indices, by slot
inline constexpr uintptr_t g_Store_017bb9a8 = 0x017bb9a8u;  // thrown weapons' template (+4 == -1: infinite)
inline constexpr uintptr_t g_Rel_InfiniteAmmo = 0x00df8b10u;
// A reload is possible: EAX = weapon -> AL.
inline constexpr Function<bool(uint32_t weapon)> Weapon_CanReload{"Weapon_CanReload", 0x0051f660u, {EAX}};
// Reload, cdecl(weapon, bForce) -> AL; thunk lazily patched to native
// 0x004bc0c0. bForce (static 2026-12-22): no busy check and no inv +0x20
// write; +0x32 |= 1, event 0xe8b72721, then Weapon_FinishReload at once.
inline constexpr Function<bool(uint32_t weapon, uint32_t force)> Weapon_Reload{"Weapon_Reload", 0x0051f970u, {STK, STK}};
// The dry-fire condition (the controller's, before Weapon_DryFire): EAX = weapon
// -> AL: clip and reserve 0, reserve not infinite, owner not InfiniteAmmo,
// refire <= 0, not reloading.
inline constexpr Function<bool(uint32_t weapon)> Weapon_IsOutOfAmmo{"Weapon_IsOutOfAmmo", 0x0051de40u, {EAX}};
// The empty click: EAX = weapon; thunk lazily patched to native 0x004eaa40.
inline constexpr Function<void(uint32_t weapon)> Weapon_DryFire{"Weapon_DryFire", 0x0051f630u, {EAX}};
// Queues a 0x18-byte character command {human, id, f0, f1, f2, extra} (ECX)
// for the command drain after Player_FrameUpdate (id 3 = stance, extra 2 = raised).
inline constexpr Function<void(const void *record)> CharCmdQueue_Post{"CharCmdQueue_Post", 0x004bdfd0u, {ECX}};
// The three floats the controller's stance commands carry (copied raw).
inline constexpr uintptr_t g_StanceCommandFloats = 0x011756f0u;
// Builds a 0x30-byte event record into EAX (+0 ECX, +4 id, +8 a, +0xc b,
// +0x10 c, +0x1c 0, +0x20 XMM0, +0x24 d, +0x28 e, +0x2c 0, +0x2d bit 0 = f);
// returns EAX; ret 0x1c.
inline constexpr Function<uint8_t *(uint32_t ecx, uint8_t *out, uint32_t id, uint32_t a, uint32_t b, uint32_t c,
                                    uint32_t d, uint32_t e, uint32_t f, float radius)>
    Event_BuildRecord30{"Event_BuildRecord30", 0x004b7ba0u, {ECX, EAX, STK, STK, STK, STK, STK, STK, STK, XMM0}};
// Posts such a record (stdcall(record), ret 4; stolen-instruction slot, body 0x004f1275).
inline constexpr Function<void(const uint8_t *record)> FUN_004f1260{"FUN_004f1260", 0x004f1260u, {STK}};
inline constexpr uint32_t kEventDryFireNoise = 0x4997b44au;  // the controller's dry-fire event (radius 50.0, 0x00b984ac)
inline constexpr uint32_t kAnimEventFireWhileReloading = 0xfa39962eu;
// Thrown weapons' release continuation: cdecl(owner, rw, b).
inline constexpr Function<void(uint32_t owner, void *rw, uint32_t b)> Weapon_BeginThrowAnim{
    "Weapon_BeginThrowAnim", 0x00519430u, {STK, STK, STK}};

// ---- secondaries: explosives and the C4 detonator (explosives.md) ----
// WeaponThrown (template, store 0x017bb9a8 = g_Store_017bb9a8): the thrown classes' rows.
inline constexpr uintptr_t g_Store_WeaponThrown = g_Store_017bb9a8;
namespace weapon_thrown {
inline constexpr uintptr_t kAmmoTemplate = 0x00;      // u32: the projectile's template
inline constexpr uintptr_t kMaxReserve = 0x04;        // i32: -1 = infinite
inline constexpr uintptr_t kTriggerTemplate = 0x0c;   // u32: equipped as a temporary secondary after a throw (C4 -> C4 Detonator)
inline constexpr uintptr_t kPitchLowest = 0x10;       // float degrees (ReticlePitch Lowest / Middle / Highest)
inline constexpr uintptr_t kPitchMiddle = 0x14;
inline constexpr uintptr_t kPitchHighest = 0x18;
inline constexpr uintptr_t kVelocityLowest = 0x1c;    // float m/s at those pitches
inline constexpr uintptr_t kVelocityMiddle = 0x20;
inline constexpr uintptr_t kVelocityHighest = 0x24;
inline constexpr uintptr_t kThrowAngle = 0x28;        // float degrees added to the aim pitch
inline constexpr uintptr_t kGravityScale = 0x2c;      // float
inline constexpr uintptr_t kFlags = 0x30;             // u8: bit 0 bCook, bit 1 bLeftHanded
}  // namespace weapon_thrown
// WeaponTrigger (template): the detonator's {TriggerName +0, bBroadcast +4 bit 0}.
inline constexpr uintptr_t g_Store_WeaponTrigger = 0x017bb9f8u;
namespace weapon_trigger {
inline constexpr uintptr_t kTriggerName = 0x00;  // u32: the projectile-owner relation's child key it sets off
inline constexpr uintptr_t kFlags = 0x04;        // u8: bit 0 bBroadcast (any thrower's projectiles, not only the owner's)
}  // namespace weapon_trigger
// The projectile-owner relation: parent = a thrown projectile (registered by
// Inventory_SpawnHeldProjectile), child = 0xCAF30DA8 for every one of them,
// record +0 = the thrower. TriggerEvent_Dispatch walks it by child (index
// rel +0x50); the row's parent handle is rel +0x44[row].
inline constexpr uintptr_t g_Rel_ProjectileOwner = 0x00df8290u;
inline constexpr uint32_t kTriggerNameThrown = 0xCAF30DA8u;  // the child key; the C4 Detonator's TriggerName
inline constexpr uintptr_t kRelParentTable = 0x44;           // u32 *: parent handle by row
// The action states Weapon_PullTrigger requests for thrown / trigger weapons
// (EventQueue12_Post {owner, state, 0}; names by hash, explosives.md).
inline constexpr uint32_t kActionGrabGrenade = 0x10fb87afu;
inline constexpr uint32_t kActionAIGrabGrenade = 0x526719ddu;   // bAlt
inline constexpr uint32_t kActionGrabGrenadeAlt = 0x9332feb1u;  // FUN_006cdab0(owner) (name unknown)
inline constexpr uint32_t kActionTriggerDetonator = 0x0798a42du;
// The instant secondary switch: cdecl(human, weapon | 0 = the next one) -> 1 /
// 0 (refused: locked, a busy weapon that isn't a reloading gun, nothing to
// switch to). Rotates inv +4 / +0x10 / +0x14; Inventory_Unequip the old one
// (a TYPE 1 stays where it is; a kept temporary link with flag 8 is
// destroyed), Inventory_PutInHand the new one (no attach for TYPE 1). The
// picker (Inventory_PickNextPrimary(1, 0, current)) only when +0x10 is empty;
// no reserve check anywhere (an empty explosive is selectable). Plaintext.
// Reimplemented (reimpl/weapons/inventory_secondary.hpp).
inline constexpr Function<bool(uint32_t human, uint32_t weapon)> Inventory_SwitchSecondary{
    "Inventory_SwitchSecondary", 0x00527d50u, {STK, STK}};
// The object-label relation (LuaObject_AddLabel / RemoveLabel): parent = an
// object, child = a label hash. Inventory_SwitchSecondary asks it whether the
// previous secondary carries the label 0xCAF30DA8 (kTriggerNameThrown).
inline constexpr uintptr_t g_Rel_ObjectLabel = 0x00df7108u;
// The animation event createexplosiveprop's work, cdecl(human): with inv +0x1c
// empty and a busy thrown weapon (inv +0x20): reserve -1 (refused at 0 unless
// infinite), the projectile spawned from WeaponThrown AmmoTemplate, linked to
// the palm (bLeftHanded: the left), inv +0x1c = it, rw +0x2c |= 2; its fuse
// runs from now. Plaintext.
inline constexpr Function<void(uint32_t human)> Inventory_SpawnHeldProjectile{
    "Inventory_SpawnHeldProjectile", 0x0051a3a0u, {STK}};
// Spawns a temporary weapon from a template and equips it: EAX = human,
// cdecl(template, a2, a3, bKeep, bPull) -> the weapon | 0. bKeep: link flag 4
// (kept on unequip until flag 8) and, with inv +0x14 set, re-equips the
// existing kept temporaries instead of spawning; bPull: pulls its trigger at
// once (the designator). Refused while a busy weapon isn't a reloading gun.
// Entry `sub esp,0x58; jmp 0x004be0c8` (gate) -> body 0x00529e98.
inline constexpr Function<uint32_t(uint32_t human, uint32_t tmpl, uint32_t a2, uint32_t a3, uint32_t keep, uint32_t pull)>
    Inventory_EquipTemporaryWeapon{"Inventory_EquipTemporaryWeapon", 0x00529e90u, {EAX, STK, STK, STK, STK, STK}};
// EAX = weapon, ESI = direction (vec3) -> AL: rw +0 = the zero vector at
// 0x011756f0, rw +0xc = direction.
inline constexpr Function<bool(uint32_t weapon, const float *dir)> Weapon_SetAimDir{
    "Weapon_SetAimDir", 0x0051ff60u, {EAX, ESI}};
// EventQueue12_Post (below) is the 12-byte animation message post; EventQueue16_Post the 16-byte weapon message post.

// Inventory_Unequip: EAX = weapon, cdecl(human) -> AL (relocated mutated
// native 0x02974000; thunk `jmp [slot]`): event 0xd8db0afe, link flag 1
// cleared, a temporary link destroyed, else the holster attach. No busy check.
inline constexpr Function<bool(uint32_t weapon, uint32_t human)> Inventory_Unequip{
    "Inventory_Unequip", 0x00527310u, {EAX, STK}};

// Per-frame weapon visibility of a human: EAX = human, cdecl(mode) (0 all
// shown, 1 all hidden, 2 holstered primaries hidden); thunk `jmp [slot]` ->
// relocated native 0x02975000. Reimplemented and entered from its four
// plaintext call sites (reimpl/weapons/inventory_visibility.hpp).
inline constexpr Function<void(uint32_t human, uint32_t mode)> Inventory_SetWeaponVisibility{
    "Inventory_SetWeaponVisibility", 0x00529ce0u, {EAX, STK}};
// Shows / hides a weapon (instance hidden bit; hiding posts 0x8e6c18e):
// ESI = weapon, cdecl(bVisible); thunk lazily patched to native 0x00607230.
inline constexpr Function<void(uint32_t weapon, uint32_t visible)> Weapon_SetVisible{
    "Weapon_SetVisible", 0x0051a580u, {ESI, STK}};
// A hidden weapon's reset (thiscall(rw), weapon; ret 4): trigger / aim-dirty
// bits cleared, a reload completed (Weapon_Reload bForce), refire 0, inv +0x20
// cleared if it's this weapon.
inline constexpr Function<void(RuntimeWeapon *rw, uint32_t weapon)> Weapon_ResetOnHide{
    "Weapon_ResetOnHide", 0x0051b090u, {ECX, STK}};

using g_WeaponFloat_MinusOne = Global<float, 0x00dfcb5cu>;  // -1.0 (passed by Weapon_UpdateFire)
using g_Float_HalfPi = Global<float, 0x00df4794u>;
using g_Float_MinusHalf = Global<float, 0x00dfcca4u>;
using g_Byte_0179b880 = Global<uint8_t, 0x0179b880u>;

inline constexpr uintptr_t g_Rel_RuntimeEquipmentLink = 0x00df8510u;

// Ownership operations (weapon_inventory.md).
// Adds a weapon object to a human: owner, physics off, an EquipmentLink record (holstered).
inline constexpr Function<void(uint32_t weapon, uint32_t human)> Inventory_AddWeapon{
    "Inventory_AddWeapon", 0x00527530u, {EAX, STK}};
// Makes an owned weapon the one in hand (link = its EquipmentLink record):
// inv +0, link flag 1, re-links it to the hand (Equipment +0x10) with
// Relation_Set (a link record keyed (human, weapon) is overwritten). Doesn't
// clear the hidden bit. False (0) when the inventory is locked (flag 8) or a
// busy weapon isn't reloading. cdecl (reimplemented:
// reimpl/weapons/inventory_draw.hpp).
inline constexpr Function<bool(uint32_t human, uint32_t weapon, uint8_t *link)> Inventory_EquipWeapon{
    "Inventory_EquipWeapon", 0x0052a490u, {STK, STK, STK}};
// Detaches and drops a weapon into the world (physics on, a (0, 2, 0) impulse, SceneObject +0x1a |= 2).
inline constexpr Function<void(uint32_t human, uint32_t weapon)> Inventory_DropWeapon{
    "Inventory_DropWeapon", 0x00528330u, {STK, STK}};
// Instant unequip (no animation), cdecl(human, weapon | 0 = inv +0): returns
// early when the inventory is locked (flag 8) or a busy weapon (inv +0x20)
// isn't reloading; otherwise cancels the busy reload, Inventory_Unequip
// (EAX = weapon, cdecl human; event 0xd8db0afe, link flag 1 cleared, the stock
// holster attach: Inventory_FindFreeHolsterSlot, else parent 0 + hidden;
// inv +0 = 0, inv +0xc = weapon), clears inv flag 4, and draws the pending
// weapon if flag 2.
// (Plaintext 0x00527750..0x0052780d; reimplemented: reimpl/weapons/inventory_holster_done.hpp.)
inline constexpr Function<void(uint32_t human, uint32_t weapon)> Inventory_OnHolsterDone{
    "Inventory_OnHolsterDone", 0x00527750u, {STK, STK}};
// Removes a weapon from a human (EAX = weapon, cdecl human; through the
// relocated mutated 0x03280000): clears it from inv +0/+4/+0xc/+0x10/+0x14/
// +0x20, Inventory_RemoveWeapon (owner cleared, EquipmentLink and
// RuntimePhysicalLink records deleted). False when the inventory is locked.
// Lua Human.EnableWeapons / DisableWeapons (cdecl(L), the human handle at
// argument 1): both call the shared body LuaHuman_SetWeaponsEnabled (cdecl(L,
// bEnable); thunk, slot 0x024dc578 -> mutated native 0x024def30). Disable:
// Inventory_OnHolsterDone(human, 0) (the instant unequip of the gun in hand),
// all weapons hidden (visibility mode 1), inventory locked (flag 8).
// LuaHuman_DisableWeapons is reimplemented (reimpl/weapons/lua_disable_weapons.hpp).
inline constexpr Function<int(void *lua, int enable)> LuaHuman_SetWeaponsEnabled{
    "LuaHuman_SetWeaponsEnabled", 0x005be040u, {STK, STK}};
inline constexpr Function<int(void *lua)> LuaHuman_DisableWeapons{"LuaHuman_DisableWeapons", 0x005be220u, {STK}};
// Lua Human.Inventory.GetAllWeapons(human [, bSkipTemporary]) -> table of
// weapon handles (docs/reverse_engineering/savegame.md); cdecl(L) -> int.
// Reimplemented (reimpl/weapons/lua_get_all_weapons.hpp).
inline constexpr Function<int(void *lua)> LuaHuman_GetAllWeapons{"LuaHuman_GetAllWeapons", 0x005bed50u, {STK}};
inline constexpr Function<bool(uint32_t weapon, uint32_t human)> Inventory_DetachWeapon{
    "Inventory_DetachWeapon", 0x00528180u, {EAX, STK}};
// reserve = clamp(reserve + magazines, 0, max incl. the owner's upgrade
// level); clip untouched. cdecl; thunk lazily patched to native 0x006bc540.
// The owner must be a player or none (its controller store isn't null-checked).
inline constexpr Function<bool(uint32_t weapon, int magazines)> Weapon_AddAmmo{
    "Weapon_AddAmmo", 0x0051fec0u, {STK, STK}};
// Queues a local object for deferred destruction (EAX = handle; thunk lazily
// patched to native 0x024e8b70). No inventory or link cleanup: detach first.
inline constexpr Function<void(uint32_t handle)> Object_DestroyPickup{"Object_DestroyPickup", 0x00528850u, {EAX}};
// Generic insert-or-update of a relation record, stdcall (relation, parent,
// child, key, record*), ret 0x14. RuntimePhysicalLink: key = child, record =
// PhysicalLinkRecord.
inline constexpr Function<void(const void *rel, uint32_t parent, uint32_t child, uint32_t key, const void *record)>
    Relation_Set{"Relation_Set", 0x00649110u, {STK, STK, STK, STK, STK}};
// The object's instance record (EAX = handle) or null; its u16 +0x10 bit 0 is
// the hidden bit (the holster attach sets it for a gun with no free slot,
// Inventory_DropWeapon / LuaObject_SetVisible clear it).
inline constexpr Function<uint8_t *(uint32_t handle)> Object_GetSceneInstance{"Object_GetSceneInstance", 0x00649bf0u, {EAX}};
inline constexpr uintptr_t kInstanceFlags = 0x10;  // u16, bit 0 hidden

// RuntimePhysicalLink record (weapon_attachment.md): composed every frame as
// child world = parent hardpoint (on the parent object) x local.
struct PhysicalLinkRecord {
    uint32_t parent_hash;  // +0 hardpoint (or bone-name) hash on the parent
    uint32_t child;        // +4 handle
    Pose local;            // +8
};
static_assert(sizeof(PhysicalLinkRecord) == 0x28);

// RuntimeEquipmentLink record (relation 0x00df8510, 0x0c bytes; generic
// relation storage, copied raw by Relation_Set / the record copy slot).
namespace equipment_link {
inline constexpr uintptr_t kWeapon = 0x00;     // u32 handle
inline constexpr uintptr_t kHardpoint = 0x04;  // u32: the attachment hardpoint (parent hash), 0 = none (hidden)
inline constexpr uintptr_t kFlags = 0x08;      // u8 bitfield unit: 1 in hand, 2 temporary, 4 temporary kept on holster,
                                               // 8 (Inventory_Unequip), 0x10 attach pending
// +0x09..+0x0b: padding. No engine code initialises or reads it: the flags
// are a byte-wide bitfield unit (every access is a byte op), Inventory_AddWeapon
// builds a fresh record writing +0/+4/+8 only, and the record copy in
// FUN_00672fc0 rebuilds +8 and leaves +9..+0xb as stack garbage
// (docs/reverse_engineering/weapon_inventory.md#equipmentlink-padding).
inline constexpr uintptr_t kPadding = 0x09;
inline constexpr uint8_t kInHand = 1, kTemporary = 2, kAttachPending = 0x10;
// A kept temporary (2 | 4: Inventory_EquipTemporaryWeapon's bKeep, the C4
// detonator) survives an unequip until 8 is set too (a trigger weapon's
// Weapon_ReleaseTrigger sets it: the detonator after a detonation).
inline constexpr uint8_t kKept = 4, kKeptDone = 8;
}  // namespace equipment_link

// ---- holster placement and the draw / equip primitives (weapon_inventory.md
// "Give, remove, draw and holster paths"; weapon_attachment.md#holster-slots).
// The six below are reimplemented (reimpl/weapons/inventory_holster.hpp,
// inventory_draw.hpp); these declare their entries.

// Attaches an owned weapon: holster (bHolsterFree: the first free holster
// slot; bReholster: the slot its link +4 names, the first free when +4 is 0)
// or, neither, the hand. EAX = Equipment | 0, EDI = weapon, cdecl(human,
// link | 0, bHolsterFree, bReholster); void.
inline constexpr Function<void(const uint8_t *equipment, uint32_t weapon, uint32_t human, uint8_t *link,
                               bool holster_free, bool reholster)>
    Inventory_AttachToHardpoint{"Inventory_AttachToHardpoint", 0x00527110u, {EAX, EDI, STK, STK, STK, STK}};
// Holsters a weapon by its link's +4, else the first free slot (a temporary
// link is destroyed instead), then Weapon_SetOwner. EDI = weapon, cdecl(human,
// link); AL = 1. Prologue `jmp [0x024d2da4]` stands in for the stolen
// `sub esp,0xd8` (gate 0x004adbd0); the body follows at 0x0052a2a2.
inline constexpr Function<bool(uint32_t weapon, uint32_t human, uint8_t *link)> Inventory_AttachToHolster{
    "Inventory_AttachToHolster", 0x0052a290u, {EDI, STK, STK}};
// The primary draw funnel: weapon | 0 (= pick), EAX; cdecl(human, bAttach);
// void. Its prologue jumps through the gate 0x0050f6d7 (loads ECX = the
// RuntimeInventory store from 0x024db2c8) back into the body.
inline constexpr Function<void(uint32_t weapon, uint32_t human, bool attach)> Inventory_DrawWeapon{
    "Inventory_DrawWeapon", 0x00527950u, {EAX, STK, STK}};
// Instant primary switch (the give's bInHand): cdecl(human, weapon | 0); void.
inline constexpr Function<void(uint32_t human, uint32_t weapon)> Inventory_SetPrimaryInstant{
    "Inventory_SetPrimaryInstant", 0x00527b70u, {STK, STK}};

// Their callees.
// HolsterSlot records: relation 0x00df6988, one set per weapon (+0 Priority,
// +4 LocalHardpoint on the weapon, +8 RemoteHardpoint on the human, +0xc..+0x18
// stow/equip idle/run actions).
inline constexpr uintptr_t g_Rel_HolsterSlot = 0x00df6988u;
namespace holster_slot {
inline constexpr uintptr_t kLocalHardpoint = 0x04, kRemoteHardpoint = 0x08, kEquipIdle = 0x14, kEquipRun = 0x18;
}  // namespace holster_slot
// The slot whose RemoteHardpoint == hash, free of other children and on the
// rig, or null. cdecl(human, weapon, hash); thunk lazily patched to native 0x025022d0.
inline constexpr Function<const uint8_t *(uint32_t human, uint32_t weapon, uint32_t hash)>
    Inventory_FindHolsterSlotByHardpoint{"Inventory_FindHolsterSlotByHardpoint", 0x00526a70u, {STK, STK, STK}};
// The first free holster slot on the rig, or null. EAX = weapon, cdecl(human).
inline constexpr Function<const uint8_t *(uint32_t weapon, uint32_t human)> Inventory_FindFreeHolsterSlot{
    "Inventory_FindFreeHolsterSlot", 0x00526d50u, {EAX, STK}};
// The rigid inverse of a 4x4 matrix (ECX) into ESI; returns ESI.
inline constexpr Function<float *(const float *m, float *out)> Matrix_MakeWorldToView{
    "Matrix_MakeWorldToView", 0x004017d0u, {ECX, ESI}};
// RuntimeWeapon +0x18 owner / +0x1c owner entry; cdecl(weapon, owner).
inline constexpr Function<void(uint32_t weapon, uint32_t owner)> Weapon_SetOwner{
    "Weapon_SetOwner", 0x00520020u, {STK, STK}};
// Destroys a temporary weapon (EAX = human, ECX = weapon). A file-level VM
// stub (slot 0x024dcec4 -> 0x02561280 -> VM entry), never seen patched.
inline constexpr Function<void(uint32_t human, uint32_t weapon)> FUN_00528210{
    "FUN_00528210", 0x00528210u, {EAX, ECX}};
// EDI = handle -> its PhysicsActor (vt +0x20 RemoveFromWorld), or null.
inline constexpr Function<void *(uint32_t handle)> Physics_GetActor{"Physics_GetActor", 0x00432750u, {EDI}};
inline constexpr Method<void(void *actor)> PhysicsActor_RemoveFromWorld{"PhysicsActor_RemoveFromWorld", 0x20, {ECX}};
// Puts a weapon in the hand (flag 1, owner, event 0x78b68f3b, the hand
// attach when bAttach): EAX = weapon, cdecl(human, bAttach); relocated native 0x02976000.
inline constexpr Function<void(uint32_t weapon, uint32_t human, bool attach)> Inventory_PutInHand{
    "Inventory_PutInHand", 0x005273c0u, {EAX, STK, STK}};
// Posts a 16-byte weapon message {handle, id, 0, arg} (ESI) to the weapon
// event queue (Inventory_AddWeapon: 0x8602e37d, the equip: 0x78b68f3b).
inline constexpr Function<void(const uint32_t *msg)> EventQueue16_Post{"EventQueue16_Post", 0x00520ef0u, {ESI}};
// Posts a 12-byte animation message {human, action, 0} (ESI): plays a human action.
inline constexpr Function<void(const uint32_t *msg)> EventQueue12_Post{"EventQueue12_Post", 0x00423e50u, {ESI}};
// EAX = human -> AL: picks the run (true) or idle equip action
// (Inventory_DrawPending); thunk lazily patched to native 0x024f2b60.
inline constexpr Function<bool(uint32_t human)> thunk_FUN_02560ca0{"thunk_FUN_02560ca0", 0x0051dc60u, {EAX}};
// The human's action-graph relation (Relation_GetRecordOrDefault(rel, human) -> slot; *slot
// == 0: no equip action plays, the draw attaches at once).
inline constexpr uintptr_t g_Rel_00df8990 = 0x00df8990u;
// A function-local static's init guard the attaches set (bit 0).
using g_StaticGuard_0198d180 = Global<uint32_t, 0x0198d180u>;
inline constexpr uint32_t kEventWeaponEquipped = 0x78b68f3bu;

// The weapon picker: switch the primary (human, weapon | 0 = cycle), cdecl,
// AL (reimplemented: reimpl/weapons/inventory_switch.hpp).
inline constexpr Function<bool(uint32_t human, uint32_t weapon)> Inventory_SwitchPrimary{
    "Inventory_SwitchPrimary", 0x00527a30u, {STK, STK}};
// Its callees. Holster with the stow animation (sets the switching state),
// cdecl(human), AL.
inline constexpr Function<bool(uint32_t human)> Inventory_HolsterPrimary{
    "Inventory_HolsterPrimary", 0x00527620u, {STK}};
// Draw the pending primary (inv +0xc), else the next, playing its holster
// slot's equip action; cdecl(human), AL (reimplemented:
// reimpl/weapons/inventory_draw.hpp).
inline constexpr Function<bool(uint32_t human)> Inventory_DrawPending{"Inventory_DrawPending", 0x00527810u, {STK}};
// The next primary to draw: EAX = human, cdecl(0, 0, current); thunk lazily
// patched to native 0x02500f50.
inline constexpr Function<uint32_t(uint32_t human, uint32_t a1, uint32_t a2, uint32_t current)>
    Inventory_PickNextPrimary{"Inventory_PickNextPrimary", 0x00527010u, {EAX, STK, STK, STK}};
// EDI = human -> AL: a player object's +0x20 is this human (inferred).
inline constexpr Function<bool(uint32_t human)> FUN_006cda20{"FUN_006cda20", 0x006cda20u, {EDI}};

// The relation's record for (parent, child), or null.
inline constexpr Function<void *(const void *rel, uint32_t child, uint32_t parent)> Relation_FindRecord{
    "Relation_FindRecord", 0x006493d0u, {EAX, ECX, STK}};
// Relation iteration (static 2026-12-22, from LuaHuman_GetAllWeapons
// 0x005bed50, the Lua "GetAllWeapons" binding): a 0x20-byte iterator over one
// key's records. RelationIter_Begin takes a visited-set node from the pool at
// 0x00edaac0 (lock 0x00edaaa4) and steps to the first record; the caller
// returns the node when done (RelationIter_End, inlined in the original).
struct RelationIter {
    const uint8_t *rel;          // +0x00 the relation object
    int32_t index;               // +0x04 position in the key's index list, < 0 = done
    uint32_t key;                // +0x08 current key (walks to the template when include_template)
    uint32_t first_key;          // +0x0c
    int32_t step;                // +0x10
    uint8_t include_template;    // +0x14 also the key's template ancestors' records
    uint8_t pad15[3];
    const uint8_t *index_list;   // +0x18 rel +0x34 (by_parent) or +0x50; its +0x14 = the row array
    uint8_t *visited;            // +0x1c the pool node
};
static_assert(sizeof(RelationIter) == 0x20 && offsetof(RelationIter, index_list) == 0x18);
// EAX = key, ESI = iterator, stdcall(rel, include_template, by_parent), ret 0xc; returns the iterator.
inline constexpr Function<RelationIter *(uint32_t key, RelationIter *it, const void *rel, uint32_t include_template,
                                         uint32_t by_parent)>
    RelationIter_Begin{"RelationIter_Begin", 0x00649980u, {EAX, ESI, STK, STK, STK}, Pops{12}};
// stdcall(iterator), ret 4: the next record (index < 0 at the end).
inline constexpr Function<void(RelationIter *it)> RelationIter_Next{"RelationIter_Next", 0x00649a10u, {STK}, Pops{4}};
inline constexpr uintptr_t g_RelationIterPoolLock = 0x00edaaa4u;  // CRITICAL_SECTION
inline constexpr uintptr_t g_RelationIterPool = 0x00edaac0u;      // free list head; a node's +0x18 = next
// The current record's other side (the child when iterating by parent): rel
// +0x60 handle table indexed by the row.
inline uint32_t RelationIter_Child(const RelationIter &it)
{
    const uint32_t row = reinterpret_cast<const uint32_t *const *>(it.index_list + 0x14)[0][it.index];
    return reinterpret_cast<const uint32_t *const *>(it.rel + 0x60)[0][row];
}
// The current record's key: rel +0x6c key table indexed by the row. A record
// is identified by (parent, key): Relation_Set on a relation with flag bit 0
// (rel +0x08) walks the parent's records and updates the one whose key
// matches, else inserts. Our own links use key = child; the template spawn
// (Object_InstantiateTemplate, Relation_Set at 0x006732de) uses the template
// link record's +4 (static 2026-12-27; Relation_FindRecord(child, parent)
// doesn't find those: live 2026-12-27).
inline uint32_t RelationIter_Key(const RelationIter &it)
{
    const uint32_t row = reinterpret_cast<const uint32_t *const *>(it.index_list + 0x14)[0][it.index];
    return reinterpret_cast<const uint32_t *const *>(it.rel + 0x6c)[0][row];
}
// The current record (the original's inline paged-storage lookup): row <
// rel +0x18 (count) -> page rel +0x70[row >> rel +0x26] + (row & (rel +0x20
// - 1)) * (s16) rel +0x24; null past the count.
inline uint8_t *RelationIter_Record(const RelationIter &it)
{
    const int32_t row = reinterpret_cast<const int32_t *const *>(it.index_list + 0x14)[0][it.index];
    const uint8_t *rel = it.rel;
    if (row >= *reinterpret_cast<const int32_t *>(rel + 0x18)) return nullptr;
    const uint32_t mask = *reinterpret_cast<const uint32_t *>(rel + 0x20) - 1;
    const int16_t stride = *reinterpret_cast<const int16_t *>(rel + 0x24);
    const uint8_t shift = rel[0x26];
    uint8_t *const *pages = *reinterpret_cast<uint8_t *const *const *>(rel + 0x70);
    return pages[row >> shift] + static_cast<int32_t>(static_cast<uint32_t>(row) & mask) * stride;
}
// Returns the iterator's node to the pool, as the original's epilogue does.
inline void RelationIter_End(RelationIter &it)
{
    auto *lock = reinterpret_cast<CRITICAL_SECTION *>(g_RelationIterPoolLock);
    auto *&head = *reinterpret_cast<uint8_t **>(g_RelationIterPool);
    EnterCriticalSection(lock);
    *reinterpret_cast<uint8_t **>(it.visited + 0x18) = head;
    head = it.visited;
    LeaveCriticalSection(lock);
    it.visited = nullptr;
}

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

// An object's animated-model pose record (store 0x00df8cc4 record +0x30;
// EAX = handle, plaintext; 0 = none): the record Hardpoint_Find resolves
// hardpoints against (docs/reverse_engineering/weapon_attachment.md).
inline constexpr Function<const uint8_t *(uint32_t handle)> PoseStore_GetOwnerObject{
    "PoseStore_GetOwnerObject", 0x00649e90u, {EAX}};
namespace anim_pose_record {
inline constexpr uintptr_t kNameMap = 0x00;  // -> the skeleton's bone-name map (game/animation.hpp bone_name_map)
inline constexpr uintptr_t kBones = 0x04;    // -> published bones, 0x20 each: pos +0, quat +0x10 (model space)
inline constexpr uintptr_t kBoneStride = 0x20;
}  // namespace anim_pose_record
// The model's hardpoint set (PgHardpoints; the bone-name map's +0x08):
// records of 0xb0 bytes, looked up by hash through a sorted {hash, record
// index} array (binary search, the native 0x00403f00). A record's parent
// below the skeleton's bone count is a bone (the published bone composes
// last), else another record.
namespace pg_hardpoints {
inline constexpr uintptr_t kInNameMap = 0x08;   // bone-name map +0x08 -> the set
inline constexpr uintptr_t kRecords = 0x60;     // record array
inline constexpr uintptr_t kEntries = 0x64;     // {u32 hash, i32 record index}[count], sorted by hash
inline constexpr uintptr_t kCount = 0x6c;       // i32
inline constexpr uintptr_t kRecordSize = 0xb0;
inline constexpr uintptr_t kRecHash = 0x00;     // u32
inline constexpr uintptr_t kRecParent = 0x04;   // i16
inline constexpr uintptr_t kRecMatrix = 0x10;   // 4x4 local to the parent, row vectors
}  // namespace pg_hardpoints

}  // namespace mc2vr::game
