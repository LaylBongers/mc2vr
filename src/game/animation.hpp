// Animation: the pose (Havok hkaPose layout), skeleton, bone-name map and the
// bone-controller mechanism (docs/reverse_engineering/character_pose.md).
// Typed data and the original functions the carrier calls.
#pragma once

#include <cstdint>

#include "game/function.hpp"
#include "game/global.hpp"

namespace mc2vr::game {

// hkQsTransform: translation, rotation (quaternion x, y, z, w), scale.
struct QsTransform {
    float t[4];
    float q[4];
    float s[4];
};
static_assert(sizeof(QsTransform) == 0x30);

// The pose a controller's OnPose gets (AnimSystem_PoseTask's stack hkaPose).
// model[i] = model[parent[i]] ∘ local[i] (Pose_CalcBoneModelSpace); scale
// composes per component, so a bone's local scale shrinks its subtree.
// Pose_SyncModelSpace (0x00878d30) runs right after the controllers: while
// modelInSync is 0 it rebuilds every model-dirty bone, parents first, and the
// model-space result is what AnimSystem_PublishBonePoses publishes.
// The pose starts as the skeleton's reference pose (Pose_SetToReferencePose:
// local = reference, every flag = model dirty); the character's animation is
// itself a controller (AnimPoseController, priority 5) that overwrites every
// local transform. A full-body write from a later controller: local[i] (scale
// 1), flags[i] = kFlagModelDirty for the bone and its descendants, modelInSync
// = 0 (docs/reverse_engineering/skeleton.md).
namespace hka_pose {
inline constexpr uintptr_t kSkeleton = 0x00;     // -> skeleton
inline constexpr uintptr_t kLocal = 0x04;        // QsTransform[bones] (hkArray: data, size, capacity|flags)
inline constexpr uintptr_t kModel = 0x10;        // QsTransform[bones]
inline constexpr uintptr_t kFlags = 0x1c;        // uint32[bones]
inline constexpr uintptr_t kModelInSync = 0x28;  // u8
inline constexpr uintptr_t kLocalInSync = 0x29;  // u8
inline constexpr uint32_t kFlagLocalDirty = 0x1;  // model is authoritative, local stale
inline constexpr uint32_t kFlagModelDirty = 0x2;  // local is authoritative, model stale
}  // namespace hka_pose

// Havok 4.5 hkaSkeleton (no hkReferencedObject base; member order from the
// embedded hkaSkeleton class-member table at 0x00c900a8). The bones and the
// reference pose come from the loaded asset: no bone name is in the exe except
// the 13 the code looks up (docs/reverse_engineering/skeleton.md).
namespace hka_skeleton {
inline constexpr uintptr_t kName = 0x00;            // const char*
inline constexpr uintptr_t kParents = 0x04;         // int16[bones], -1 = root; parents precede children
inline constexpr uintptr_t kParentCount = 0x08;     // int
inline constexpr uintptr_t kBones = 0x0c;           // hkaBone*[bones]
inline constexpr uintptr_t kBoneCount = 0x10;       // int
inline constexpr uintptr_t kReferencePose = 0x14;   // QsTransform[bones], local (parent-relative)
inline constexpr uintptr_t kReferenceCount = 0x18;  // int
inline constexpr uintptr_t kFloatSlotCount = 0x20;  // int (float slots: names at +0x1c)
}  // namespace hka_skeleton

// Havok 4.5 hkaBone: {const char* name; hkBool lockTranslation}.
namespace hka_bone {
inline constexpr uintptr_t kName = 0x00;             // const char*
inline constexpr uintptr_t kLockTranslation = 0x04;  // u8
}  // namespace hka_bone

// The skeleton's bone-name map (an open-addressing hash of name hashes; the
// OnPose name-map argument): bone index = values[HashTable_FindSlot(...)], or
// the default when the slot is < 0.
namespace bone_name_map {
inline constexpr uintptr_t kSkeleton = 0x04;  // hkaSkeleton* (AnimSystem_PoseTask builds its pose from it)
inline constexpr uintptr_t kCapacity = 0x14;  // u32
inline constexpr uintptr_t kValues = 0x1c;    // int32*
inline constexpr uintptr_t kKeys = 0x20;      // u32*
inline constexpr uintptr_t kDefault = 0x24;   // int32
}  // namespace bone_name_map

// Bone-name hash (the name-map key; Lti_LazyNameHash 0x008244a0, EDX = name):
// FNV-1a over the bytes OR 0x20 (sign-extended), seed 0x811c9dc5 (the
// runtime-patched seed slot 0x024db084 holds it statically), then one more
// round with 0x2a; "" -> 0. g_BodyBoneHashes / g_BoneHash_Head are this hash
// of "Bone_*" strings (static init 0x00a74e80).
constexpr uint32_t bone_name_hash(const char *s)
{
    if (s == nullptr || *s == '\0') return 0;
    uint32_t h = 0x811c9dc5u;
    for (; *s != '\0'; s++) h = (h ^ ((uint32_t)(int32_t)(signed char)*s | 0x20u)) * 0x01000193u;
    return (h ^ 0x2au) * 0x01000193u;
}

// The name hash of a skeleton bone from its hkaBone name: the asset stores
// the names as 8 hex digits of bone_name_hash ("705c4508" = Bone_Head,
// docs/reverse_engineering/skeleton.md); anything else is taken as an
// original name and hashed.
inline uint32_t hka_bone_name_hash(const char *name)
{
    if (name == nullptr) return 0;
    uint32_t h = 0;
    int n = 0;
    for (; n < 8; n++) {
        const char c = name[n];
        const int d = c >= '0' && c <= '9'   ? c - '0'
                      : c >= 'a' && c <= 'f' ? c - 'a' + 10
                      : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                             : -1;
        if (d < 0) break;
        h = (h << 4) | (uint32_t)d;
    }
    return n == 8 && name[8] == '\0' ? h : bone_name_hash(name);
}

// Slot of key (ECX) in keys (ESI) of the given capacity (stack); < 0 = absent.
inline constexpr Function<int32_t(uint32_t key, const uint32_t *keys, uint32_t capacity)> HashTable_FindSlot{
    "HashTable_FindSlot", 0x008244e0u, {ECX, ESI, STK}};

using g_BoneHash_Head = Global<uint32_t, 0x0117bfd0u>;  // the "Bone_Head" name hash (static init)

// Appends a bone controller to the object's BoneControllerRuntime (EAX =
// object handle; creating the runtime if needed, for objects with an animated
// model), sorted by the controller's priority (vtable slot 7). AL = added.
inline constexpr Function<bool(uint32_t handle, void *controller)> BoneControllerRuntime_AddController{
    "BoneControllerRuntime_AddController", 0x00685ad0u, {EAX, STK}};

// A bone controller object (BoneController_vtbl base; plate there): the vtable,
// then the runtime's list node embedded at +0x04 {next, prev, payload = the
// controller, key = priority}. Slots (thiscall, callee-popped): 0 dtor(flags)
// ret 4; 1 (1 arg) ret 4; 2 Update(dt, object handle) ret 8; 3 (4 args) ret
// 0x10; 4 () ret; 5 OnPose(name map, pose) ret 8; 6 IsDone() -> AL (true =
// BoneControllerRuntime_Update unlinks and deletes it via slot 0); 7 priority
// -> EAX; 8 type hash -> EAX; 9..15 (1 arg) ret 4.
namespace bone_controller {
inline constexpr uintptr_t kNodeOff = 0x04;
inline constexpr uintptr_t kSize = 0x14;  // vtable + node; derived data follows
inline constexpr int kSlots = 16;
// The game's own no-op bodies, for the slots a controller doesn't use.
inline constexpr uintptr_t kNoopRet4 = 0x004ccd40u;   // ret 4
inline constexpr uintptr_t kNoopRet10 = 0x00840fc0u;  // ret 0x10
inline constexpr uintptr_t kNoopRet0 = 0x006b9360u;   // ret (VirtHook_NoOp)
}  // namespace bone_controller

// The stock controller that plays a character's animation (ctor
// AnimPoseController_Ctor 0x006895c0, OnPose 0x0068a450): copies the full
// sampled local pose into the pose, so every controller of a higher priority
// sees (and may replace) the animated pose.
namespace anim_pose_controller {
inline constexpr uintptr_t kVtbl = 0x00bcda58u;
inline constexpr uint32_t kTypeHash = 0xad431bf0u;
inline constexpr int32_t kPriority = 5;
}  // namespace anim_pose_controller

}  // namespace mc2vr::game
