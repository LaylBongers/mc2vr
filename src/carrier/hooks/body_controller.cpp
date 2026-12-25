// The full-body pose writer's bone controller — see body_controller.hpp.

#include "hooks/body_controller.hpp"

#include <windows.h>

#include <cstddef>
#include <cstdint>

#include "hooks/frame_tick.hpp"
#include "log.hpp"
#include "vr/full_body.hpp"

namespace mc2vr::hooks::body_controller {

namespace {

// Engine controller layout: vtable, list node {next, prev, payload, key}, then ours.
struct Controller {
    void *const *vtbl;
    uint32_t next, prev;
    void *payload;
    int32_t key;
    uint32_t handle;  // the character it was attached to
};
static_assert(offsetof(Controller, next) == game::bone_controller::kNodeOff);
static_assert(offsetof(Controller, handle) == game::bone_controller::kSize);

Controller *g_ctrl = nullptr;  // the live one (update thread); never dereferenced
uint32_t g_handle = 0;         // its character
uint64_t g_last_pose = 0;

// hkArray {data, size, capacity|flags} at off: data if size >= n.
template <class T>
T *array_at(uint8_t *base, uintptr_t off, int n)
{
    T *data = *reinterpret_cast<T **>(base + off);
    const int32_t size = *reinterpret_cast<int32_t *>(base + off + 4);
    return data != nullptr && size >= n ? data : nullptr;
}

bool decode(uint8_t *pose, PoseView &v)
{
    using namespace game;
    if (pose == nullptr) return false;
    const uint8_t *skel = *reinterpret_cast<uint8_t *const *>(pose + hka_pose::kSkeleton);
    if (skel == nullptr) return false;
    v.skeleton = skel;
    v.bones = *reinterpret_cast<const int32_t *>(skel + hka_skeleton::kBoneCount);
    if (v.bones <= 0 || v.bones > 1024 ||
        *reinterpret_cast<const int32_t *>(skel + hka_skeleton::kParentCount) != v.bones ||
        *reinterpret_cast<const int32_t *>(skel + hka_skeleton::kReferenceCount) != v.bones) {
        return false;
    }
    v.parent = *reinterpret_cast<int16_t *const *>(skel + hka_skeleton::kParents);
    v.ref = *reinterpret_cast<QsTransform *const *>(skel + hka_skeleton::kReferencePose);
    v.bone = *reinterpret_cast<const uint8_t *const *const *>(skel + hka_skeleton::kBones);
    v.local = array_at<QsTransform>(pose, hka_pose::kLocal, v.bones);
    v.model = array_at<QsTransform>(pose, hka_pose::kModel, v.bones);
    v.flags = array_at<uint32_t>(pose, hka_pose::kFlags, v.bones);
    v.model_in_sync = pose + hka_pose::kModelInSync;
    return v.parent != nullptr && v.ref != nullptr && v.bone != nullptr && v.local != nullptr && v.model != nullptr &&
           v.flags != nullptr;
}

// ---- slot bodies (thiscall, callee-popped like the engine's) ----
void __attribute__((thiscall)) slot_dtor(Controller *self, uint32_t flags)
{
    if (g_ctrl == self) {
        MC2VR_LOG("body: controller on character %08X deleted by the engine (frame %llu)", self->handle,
                  (unsigned long long)frame_count());
        g_ctrl = nullptr;
        g_handle = 0;
        g_last_pose = 0;
    }
    if (flags & 1) HeapFree(GetProcessHeap(), 0, self);
}
void __attribute__((thiscall)) slot_update(Controller *, float /*dt*/, uint32_t /*object*/) {}
void __attribute__((thiscall)) slot_on_pose(Controller *self, const uint8_t * /*name_map*/, uint8_t *pose)
{
    if (self != g_ctrl) return;  // stale: about to be deleted
    g_last_pose = frame_count();
    PoseView v;
    if (!decode(pose, v)) {
        full_body::on_pose_undecodable(self->handle);
        return;
    }
    full_body::on_pose(self->handle, v);
}
bool __attribute__((thiscall)) slot_is_done(Controller *self) { return self != g_ctrl; }
int32_t __attribute__((thiscall)) slot_priority(Controller *) { return kPriority; }
uint32_t __attribute__((thiscall)) slot_type_hash(Controller *) { return kTypeHash; }

void *g_vtbl[game::bone_controller::kSlots];

void init_vtbl()
{
    using namespace game::bone_controller;
    for (void *&s : g_vtbl) s = (void *)kNoopRet4;  // 9..15 and 1: (1 arg) ret 4
    g_vtbl[0] = (void *)&slot_dtor;
    g_vtbl[2] = (void *)&slot_update;
    g_vtbl[3] = (void *)kNoopRet10;
    g_vtbl[4] = (void *)kNoopRet0;
    g_vtbl[5] = (void *)&slot_on_pose;
    g_vtbl[6] = (void *)&slot_is_done;
    g_vtbl[7] = (void *)&slot_priority;
    g_vtbl[8] = (void *)&slot_type_hash;
}

} // namespace

bool attach(uint32_t handle)
{
    if (handle == 0) return false;
    if (g_vtbl[0] == nullptr) init_vtbl();
    detach();

    auto *c = static_cast<Controller *>(HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(Controller)));
    if (c == nullptr) return false;
    c->vtbl = g_vtbl;
    c->handle = handle;
    g_ctrl = c;  // before the add: the add calls slot 7, and IsDone must see it as live
    g_handle = handle;
    g_last_pose = 0;
    if (!game::BoneControllerRuntime_AddController(handle, c)) {
        g_ctrl = nullptr;
        g_handle = 0;
        HeapFree(GetProcessHeap(), 0, c);
        return false;
    }
    return true;
}

void detach()
{
    g_ctrl = nullptr;  // IsDone: true from now on
    g_handle = 0;
    g_last_pose = 0;
}

uint32_t attached_handle() { return g_handle; }
uint64_t last_pose_frame() { return g_last_pose; }

} // namespace mc2vr::hooks::body_controller
