// debug_skeleton_dump — see skeleton_dump.hpp.

#include "debug/skeleton_dump.hpp"

#include <windows.h>

#include <cstddef>
#include <cstdint>
#include <cstring>

#include "game/animation.hpp"
#include "game/camera.hpp"
#include "hooks/frame_tick.hpp"
#include "log.hpp"

namespace mc2vr::skeleton_dump {

namespace {

using game::QsTransform;

// Engine controller layout: vtable, list node {next, prev, payload, key}, then ours.
struct Controller {
    void *const *vtbl;
    uint32_t next, prev;
    void *payload;
    int32_t key;
    uint32_t handle;  // the character it was attached to
    bool dumped;
};
static_assert(offsetof(Controller, next) == game::bone_controller::kNodeOff);
static_assert(offsetof(Controller, handle) == game::bone_controller::kSize);

// The runtime's list node, as the controllers embed it (PrioList_InsertSorted).
struct Node {
    Node *next, *prev;
    void *payload;  // the controller; 0 on the list head (runtime+0x14)
    int32_t key;    // priority; 0x7fffffff on the head
};

// After every stock controller seen (priorities 1..100, per-instance ones
// included), so the dump shows the final pose the controllers hand on.
constexpr int32_t kPriority = 1000;
constexpr uint32_t kTypeHash = 0x4d435344u;  // "MCSD"; no game type uses it
constexpr int kMaxCharacters = 4;
constexpr int32_t kMaxBones = 512;

bool g_enabled = false;
uint32_t g_done[kMaxCharacters];  // characters already dumped (or being dumped)
int g_done_count = 0;
Controller *g_ctrl = nullptr;  // the pending one (update thread)
uint64_t g_retry_frame = 0;
uint32_t g_failed = 0;

bool readable(const void *p, size_t n) { return p != nullptr && !IsBadReadPtr(p, n); }

// A NUL-terminated name, or "?" if unreadable or overlong.
const char *safe_name(const char *s, char (&buf)[64])
{
    if (!readable(s, 1)) return "?";
    size_t i = 0;
    for (; i + 1 < sizeof(buf); i++) {
        if (!readable(s + i, 1)) return "?";
        buf[i] = s[i];
        if (s[i] == '\0') return buf;
    }
    buf[i] = '\0';
    return buf;  // truncated
}

void qrot(const float q[4], const float v[3], float out[3])
{
    // v + 2w(q×v) + 2q×(q×v)
    const float cx = q[1] * v[2] - q[2] * v[1], cy = q[2] * v[0] - q[0] * v[2], cz = q[0] * v[1] - q[1] * v[0];
    const float dx = q[1] * cz - q[2] * cy, dy = q[2] * cx - q[0] * cz, dz = q[0] * cy - q[1] * cx;
    out[0] = v[0] + 2.0f * (q[3] * cx + dx);
    out[1] = v[1] + 2.0f * (q[3] * cy + dy);
    out[2] = v[2] + 2.0f * (q[3] * cz + dz);
}

void qmul(const float a[4], const float b[4], float out[4])
{
    out[0] = a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1];
    out[1] = a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0];
    out[2] = a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3];
    out[3] = a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2];
}

void log_controllers(const Controller *self)
{
    // From our node back to the list head (payload 0), then forward over the list.
    const Node *n = reinterpret_cast<const Node *>(&self->next);
    for (int i = 0; i < 128 && readable(n, sizeof(Node)) && n->payload != nullptr; i++) n = n->prev;
    if (!readable(n, sizeof(Node)) || n->payload != nullptr) {
        MC2VR_LOG("skel: controller list: head not found");
        return;
    }
    const Node *head = n;
    int i = 0;
    for (n = head->next; i < 128 && n != head && readable(n, sizeof(Node)) && n->payload != nullptr; n = n->next, i++) {
        const void *vt = readable(n->payload, 4) ? *static_cast<void *const *>(n->payload) : nullptr;
        MC2VR_LOG("skel:   controller %d: obj %p vtbl %p priority %d%s", i, n->payload, vt, n->key,
                  n->payload == self ? " (this dump)"
                  : (uintptr_t)vt == game::anim_pose_controller::kVtbl ? " (AnimPoseController)" : "");
    }
    MC2VR_LOG("skel: controller list: %d controllers", i);
}

void dump(Controller *self, const uint8_t *name_map, const uint8_t *pose)
{
    using namespace game;
    MC2VR_LOG("skel: ==== character %08X (frame %llu): name map %p, pose %p ====", self->handle,
              (unsigned long long)hooks::frame_count(), (const void *)name_map, (const void *)pose);
    log_controllers(self);

    if (!readable(pose, 0x30) || !readable(name_map, 0x28)) {
        MC2VR_LOG("skel: pose/name map unreadable");
        return;
    }
    const uint8_t *skel = *(uint8_t *const *)(pose + hka_pose::kSkeleton);
    const uint8_t *map_skel = *(uint8_t *const *)(name_map + bone_name_map::kSkeleton);
    if (!readable(skel, 0x24)) {
        MC2VR_LOG("skel: skeleton %p unreadable", (const void *)skel);
        return;
    }
    char nb[64];
    const int32_t bones = *(const int32_t *)(skel + hka_skeleton::kBoneCount);
    const int32_t nparents = *(const int32_t *)(skel + hka_skeleton::kParentCount);
    const int32_t nref = *(const int32_t *)(skel + hka_skeleton::kReferenceCount);
    const int32_t nfloat = *(const int32_t *)(skel + hka_skeleton::kFloatSlotCount);
    const int16_t *parents = *(int16_t *const *)(skel + hka_skeleton::kParents);
    const uint8_t *const *bone_ptrs = *(uint8_t *const *const *)(skel + hka_skeleton::kBones);
    const QsTransform *ref = *(QsTransform *const *)(skel + hka_skeleton::kReferencePose);
    const QsTransform *local = *(QsTransform *const *)(pose + hka_pose::kLocal);
    const uint32_t *flags = *(uint32_t *const *)(pose + hka_pose::kFlags);
    MC2VR_LOG("skel: skeleton %p (name map's %p) \"%s\": bones %d parents %d refpose %d floatslots %d", (const void *)skel,
              (const void *)map_skel, safe_name(*(const char *const *)(skel + hka_skeleton::kName), nb), bones,
              nparents, nref, nfloat);
    MC2VR_LOG("skel: pose: local %p model %p flags %p modelInSync %u localInSync %u", (const void *)local,
              *(void *const *)(pose + hka_pose::kModel), (const void *)flags, pose[hka_pose::kModelInSync],
              pose[hka_pose::kLocalInSync]);

    const uint32_t cap = *(const uint32_t *)(name_map + bone_name_map::kCapacity);
    const int32_t *values = *(int32_t *const *)(name_map + bone_name_map::kValues);
    const uint32_t *keys = *(uint32_t *const *)(name_map + bone_name_map::kKeys);
    const int32_t def = *(const int32_t *)(name_map + bone_name_map::kDefault);
    uint32_t entries = 0;
    const bool map_ok = cap > 0 && cap < 0x10000 && readable(keys, cap * 4) && readable(values, cap * 4);
    if (map_ok) {
        for (uint32_t i = 0; i < cap; i++) entries += keys[i] != 0;
    }
    MC2VR_LOG("skel: name map: capacity %u entries %u default %d%s", cap, entries, def, map_ok ? "" : " (unreadable)");

    if (bones <= 0 || bones > kMaxBones || !readable(parents, bones * 2) || !readable(ref, bones * sizeof(QsTransform))) {
        MC2VR_LOG("skel: bone arrays unreadable/implausible");
        return;
    }
    const bool have_names = readable(bone_ptrs, bones * 4);
    const bool have_local = readable(local, bones * sizeof(QsTransform)) && readable(flags, bones * 4);

    static float model_t[kMaxBones][3], model_q[kMaxBones][4], model_s[kMaxBones];
    uint32_t hash_ok = 0;
    for (int32_t i = 0; i < bones; i++) {
        const int16_t p = parents[i];
        const QsTransform &r = ref[i];
        // Reference model space (parents precede children): t = tp + qp·(sp·tl), q = qp·ql.
        if (p >= 0 && p < i) {
            const float st[3] = {r.t[0] * model_s[p], r.t[1] * model_s[p], r.t[2] * model_s[p]};
            float rt[3];
            qrot(model_q[p], st, rt);
            for (int k = 0; k < 3; k++) model_t[i][k] = model_t[p][k] + rt[k];
            qmul(model_q[p], r.q, model_q[i]);
            model_s[i] = model_s[p] * r.s[0];
        } else {
            memcpy(model_t[i], r.t, sizeof(model_t[i]));
            memcpy(model_q[i], r.q, sizeof(model_q[i]));
            model_s[i] = r.s[0];
        }

        const uint8_t *b = have_names && readable(bone_ptrs[i], 8) ? bone_ptrs[i] : nullptr;
        const char *name = b != nullptr ? safe_name(*(const char *const *)(b + hka_bone::kName), nb) : "?";
        const uint32_t h = strcmp(name, "?") == 0 ? 0 : hka_bone_name_hash(name);  // the name is the hash in hex
        int32_t mapped = -2;
        if (map_ok && h != 0) {
            const int32_t slot = HashTable_FindSlot(h, keys, cap);
            mapped = slot >= 0 ? values[slot] : def;
        }
        hash_ok += mapped == i;
        MC2VR_LOG("skel: bone %3d parent %3d %-24s hash %08X map %d%s lock %u", i, p, name, h, mapped,
                  mapped == i ? "" : " (MISMATCH)", b != nullptr ? b[hka_bone::kLockTranslation] : 0);
        MC2VR_LOG("skel:   ref T(%.4f %.4f %.4f) Q(%.4f %.4f %.4f %.4f) S(%.3f %.3f %.3f) | ref model T(%.4f %.4f %.4f)",
                  r.t[0], r.t[1], r.t[2], r.q[0], r.q[1], r.q[2], r.q[3], r.s[0], r.s[1], r.s[2], model_t[i][0],
                  model_t[i][1], model_t[i][2]);
        if (have_local) {
            const QsTransform &l = local[i];
            MC2VR_LOG("skel:   cur T(%.4f %.4f %.4f) Q(%.4f %.4f %.4f %.4f) S(%.3f) flags %X", l.t[0], l.t[1], l.t[2],
                      l.q[0], l.q[1], l.q[2], l.q[3], l.s[0], flags[i]);
        }
    }
    MC2VR_LOG("skel: %u/%d bone names resolve to their index through the name map", hash_ok, bones);

    Pose world{};
    if (PoseStore_GetPoseByHandle(self->handle, &world)) {
        MC2VR_LOG("skel: character world pos (%.3f %.3f %.3f) quat (%.4f %.4f %.4f %.4f)", world.pos[0], world.pos[1],
                  world.pos[2], world.quat[0], world.quat[1], world.quat[2], world.quat[3]);
    }
    MC2VR_LOG("skel: ==== end character %08X ====", self->handle);
}

// ---- slot bodies (thiscall, callee-popped like the engine's) ----
void __attribute__((thiscall)) slot_dtor(Controller *self, uint32_t flags)
{
    if (g_ctrl == self) g_ctrl = nullptr;
    if (flags & 1) HeapFree(GetProcessHeap(), 0, self);
}
void __attribute__((thiscall)) slot_update(Controller *, float /*dt*/, uint32_t /*object*/) {}
void __attribute__((thiscall)) slot_on_pose(Controller *self, const uint8_t *name_map, uint8_t *pose)
{
    if (self->dumped) return;
    self->dumped = true;
    dump(self, name_map, pose);
}
bool __attribute__((thiscall)) slot_is_done(Controller *self) { return self->dumped || self != g_ctrl; }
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

bool set_enabled(const char *value)
{
    if (strcmp(value, "on") == 0) g_enabled = true;
    else if (strcmp(value, "off") == 0) g_enabled = false;
    else return false;
    MC2VR_LOG("skel: debug_skeleton_dump=%s", value);
    return true;
}

void observe_target(uint32_t handle)
{
    if (!g_enabled || handle == 0 || g_done_count >= kMaxCharacters) return;
    for (int i = 0; i < g_done_count; i++) {
        if (g_done[i] == handle) return;
    }
    if (g_ctrl != nullptr) return;  // one pending at a time
    const uint64_t now = hooks::frame_count();
    if (now < g_retry_frame) return;
    if (g_vtbl[0] == nullptr) init_vtbl();

    auto *c = static_cast<Controller *>(HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(Controller)));
    if (c == nullptr) return;
    c->vtbl = g_vtbl;
    c->handle = handle;
    g_ctrl = c;  // before the add: IsDone must see it as live
    if (!game::BoneControllerRuntime_AddController(handle, c)) {
        g_ctrl = nullptr;
        HeapFree(GetProcessHeap(), 0, c);
        g_retry_frame = now + 90;  // the character may not have its animated model yet
        if (++g_failed <= 3) MC2VR_LOG("skel: add controller to character %08X failed (retrying)", handle);
        return;
    }
    g_done[g_done_count++] = handle;
    MC2VR_LOG("skel: dump controller %p attached to character %08X (priority %d)", (void *)c, handle, kPriority);
}

} // namespace mc2vr::skeleton_dump
