// Spawning, re-modelling and removing world objects the engine's own way
// (docs/reverse_engineering/asset_pipeline.md "Objects"): the calls behind
// Lua's Junk.SpawnWithModel, Object.SetModelName, Object.Attach / Detach and
// Object.Remove. Source of truth: the Ghidra plates of World_SpawnObject,
// LuaJunk_SpawnWithModel, PhysicalLink_DetachChild, Object_DestroyPickup.
#pragma once

#include <cstdint>

#include "game/camera.hpp"
#include "game/function.hpp"
#include "game/global.hpp"
#include "game/weapons.hpp"

namespace mc2vr::game {

// The object world every runtime spawn goes through (its +0x10 is the
// handle counter, post-incremented per spawn: handles aren't reused).
using g_World = Global<void *, 0x01175108u>;

// Spawns a template instance at pose: thiscall ECX = *g_World, stack
// (template id 0x8000xxxx, pose, flags), ret 0xc -> the new handle. A
// plaintext thunk to relocated native code (0x024ff780). Unlike
// Object_SpawnFromTemplate it doesn't run the handle-tree walk itself, so a
// model relation set right after it is the one the walk requests.
inline constexpr Function<uint32_t(void *world, uint32_t tmpl, const Pose *pose, uint32_t flags)> World_SpawnObject{
    "World_SpawnObject", 0x006745b0u, {ECX, STK, STK, STK}};

// Template_FindByNameHash: walks the Name relation (0x00df5bd8) by name hash
// (Lti_LazyNameHash, game::bone_name_hash) in EAX and returns the first
// negative (template) parent handle (the id World_SpawnObject takes), or 0.
// LuaAirstrike_EquipDesignator and LuaJunk_SpawnWithModel resolve template
// names through it; 52 callers. Plaintext entry with gate 0x004fd3b2 -> body
// 0x00672ec0.
inline constexpr Function<uint32_t(uint32_t name_hash)> Template_FindByNameHash{
    "Template_FindByNameHash", 0x00672eb0u, {EAX}};

// An object's model: record = the model's name hash (Relation_Set(rel,
// handle, 0, 0, &hash); Relation_GetRecordOrDefault reads it, 0 = none). No
// listeners: set before the object's handle-tree walk requests the model.
inline constexpr uintptr_t g_Rel_ObjectModel = 0x00df5c08u;
inline constexpr uint32_t kResourceTypeModel = 0x5b724250u;

// The mounted .wad packages: a pointer to the list (an array of up to 64
// package pointers, count at +0x100), searched newest first
// (docs/reverse_engineering/asset_pipeline.md "Packages"). The engine loads
// it for ResourcePackages_GetAssetState with `mov edi,[0x01174014]`.
using g_ResourcePackages = Global<const void *, 0x01174014u>;
// A resource's state in the first package (newest first) whose ASET has it:
// EDI = the package list, stack (key = {u32 name hash, u32 type hash},
// quality), ret 8. 0xff = in no mounted package.
inline constexpr uint32_t kAssetInNoPackage = 0xffu;
inline constexpr Function<uint32_t(const void *packages, const uint32_t *key, uint32_t quality)>
    ResourcePackages_GetAssetState{"ResourcePackages_GetAssetState", 0x00874ce0u, {EDI, STK, STK}};

// SceneObject record (g_Store_SceneObject) +0x1a flags: 0x02 dynamic (set by
// every runtime spawner; the dynamic-object sweep removes dynamic objects not
// linked to a player).
inline constexpr uintptr_t kSceneObjectFlags = 0x1a;
inline constexpr uint8_t kSceneObjectDynamic = 0x02;

// Removes the child's RuntimePhysicalLink record (cdecl(child)); thunk,
// runtime target PhysicalLink_DetachChild_Native 0x006c6d60.
inline constexpr Function<void(uint32_t child)> PhysicalLink_DetachChild{"PhysicalLink_DetachChild", 0x00675ce0u,
                                                                           {STK}};

// The model hash of an object, 0 = none.
inline uint32_t Object_GetModelHash(uint32_t handle)
{
    uint8_t **rec = Relation_GetRecordOrDefault(reinterpret_cast<const void *>(g_Rel_ObjectModel), handle);
    return rec != nullptr ? *reinterpret_cast<const uint32_t *>(rec) : 0u;
}

} // namespace mc2vr::game
