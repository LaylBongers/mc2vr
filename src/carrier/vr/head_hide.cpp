// See head_hide.hpp.

#include "vr/head_hide.hpp"

#include <cstdint>
#include <cstring>
#include <utility>
#include <vector>

#include "game/objects.hpp"
#include "game/scene_objects.hpp"
#include "game/weapons.hpp"
#include "log.hpp"
#include "window_report.hpp"

namespace mc2vr::head_hide {

namespace {

using namespace game;

// A copy this module set kMaterialHidden on: table entry `index`.
struct HiddenCopy {
    int32_t index;
    PgMaterial *copy;
};

// The instance the hide is applied to.
struct Applied {
    uint32_t character = 0;          // 0 = none
    MeshInstance *inst = nullptr;
    const uint8_t *model = nullptr;
    uint32_t model_hash = 0;
    int32_t flagged = 0;             // materials with kMaterialFirstPersonHidden
    std::vector<HiddenCopy> hidden;  // the bits to clear on leaving
};

bool g_enabled = true;  // conf head_hide
Applied g_applied;
uint32_t g_fp_character = 0;               // this frame's on_first_person_view, consumed per frame
std::vector<uint32_t> g_unflagged_models;  // model hashes already logged as having no flagged materials

struct Window {
    uint64_t frames, fp_frames, hidden_frames;
    uint32_t applies, clears, forgotten, max_hidden;
};
WindowReport<Window> g_window;

// The character's built scene instance, or null while it has none (a load).
MeshInstance *built_instance(uint32_t character)
{
    auto *inst = reinterpret_cast<MeshInstance *>(Object_GetSceneInstance(character));
    if (inst == nullptr) return nullptr;
    if (reinterpret_cast<uintptr_t>(inst->vftable) != kMeshInstanceVftable) {
        fatal("headhide: character %08X: scene instance %p has vtable %p, not the RenderObject's %08X", character,
              (void *)inst, inst->vftable, (unsigned)kMeshInstanceVftable);
    }
    if (inst->built == 0 || inst->materials == nullptr) return nullptr;
    return inst;
}

// The applied instance is still that character's, with its model and our
// copies in its table. If not, it may be gone: nothing of it may be touched.
bool applied_still_live()
{
    const Applied &a = g_applied;
    if (!ComponentStore_FindData(reinterpret_cast<const void *>(g_Store_SceneObject), a.character)) return false;
    if (reinterpret_cast<MeshInstance *>(Object_GetSceneInstance(a.character)) != a.inst) return false;
    if (a.inst->built == 0 || a.inst->model != a.model || a.inst->materials == nullptr) return false;
    for (const HiddenCopy &h : a.hidden) {
        if (h.index >= a.inst->materialCount || a.inst->materials[h.index] != h.copy) return false;
    }
    return true;
}

void apply(uint32_t character, MeshInstance *inst)
{
    Applied &a = g_applied;
    a = Applied{};
    a.character = character;
    a.inst = inst;
    a.model = inst->model;
    a.model_hash = Object_GetModelHash(character);
    for (int32_t i = 0; i < inst->materialCount; i++) {
        if ((inst->materials[i]->flagsA0 & kMaterialFirstPersonHidden) == 0) continue;
        a.flagged++;
        PgMaterial *const copy = RenderObject_GetOwnedMaterial(inst, i);
        if (copy == nullptr) {
            fatal("headhide: RenderObject_GetOwnedMaterial(%p, %d) returned null", (void *)inst, (int)i);
        }
        if (copy->flagsA0 & kMaterialHidden) continue;  // hidden by the asset itself: not ours to clear
        copy->flagsA0 = (uint16_t)(copy->flagsA0 | kMaterialHidden);
        a.hidden.push_back({i, copy});
    }
    g_window.w.applies++;
    MC2VR_LOG("headhide: applied | character %08X instance %p model %08X | %d materials, %d first_person_hidden, %u "
              "hidden",
              character, (void *)inst, a.model_hash, (int)inst->materialCount, (int)a.flagged,
              (unsigned)a.hidden.size());
    if (a.flagged == 0) {
        for (uint32_t h : g_unflagged_models) {
            if (h == a.model_hash) return;
        }
        g_unflagged_models.push_back(a.model_hash);
        MC2VR_LOG("headhide: WARNING model %08X has no first_person_hidden materials (a wad without the head patch?): "
                  "its head stays visible in first person",
                  a.model_hash);
    }
}

void clear(const char *why)
{
    Applied &a = g_applied;
    for (const HiddenCopy &h : a.hidden) {
        h.copy->flagsA0 = (uint16_t)(h.copy->flagsA0 & ~kMaterialHidden);
    }
    g_window.w.clears++;
    MC2VR_LOG("headhide: cleared (%s) | character %08X instance %p model %08X | %d first_person_hidden, %u shown "
              "again",
              why, a.character, (void *)a.inst, a.model_hash, (int)a.flagged, (unsigned)a.hidden.size());
    a = Applied{};
}

void forget(const char *why)
{
    const Applied &a = g_applied;
    g_window.w.forgotten++;
    MC2VR_LOG("headhide: forgotten (%s) | character %08X instance %p model %08X", why, a.character, (void *)a.inst,
              a.model_hash);
    g_applied = Applied{};
}

void log_window()
{
    Window win;
    if (!g_window.take(&win)) return;
    if (win.fp_frames == 0 && win.applies == 0 && win.clears == 0 && win.forgotten == 0) return;
    MC2VR_LOG("headhide: window frames=%llu first person %llu, hidden %llu | applies %u clears %u forgotten %u | "
              "max hidden %u | now %s",
              (unsigned long long)win.frames, (unsigned long long)win.fp_frames,
              (unsigned long long)win.hidden_frames, win.applies, win.clears, win.forgotten, win.max_hidden,
              g_applied.character != 0 ? "applied" : "off");
}

} // namespace

bool set_enabled(const char *value)
{
    if (strcmp(value, "on") == 0) g_enabled = true;
    else if (strcmp(value, "off") == 0) g_enabled = false;
    else return false;
    MC2VR_LOG("headhide: head_hide=%s%s", value, g_enabled ? "" : " (no runtime hide: the head shows in first person)");
    return true;
}

void on_first_person_view(uint32_t character) { g_fp_character = character; }

void on_cameras_updated()
{
    const uint32_t character = std::exchange(g_fp_character, 0u);
    if (!g_enabled) return;  // conf head_hide=off: nothing applied, ever
    Window &w = g_window.w;
    w.frames++;

    if (g_applied.character != 0 && !applied_still_live()) {
        forget("instance, model or table changed");
    }
    MeshInstance *const inst = character != 0 ? built_instance(character) : nullptr;
    if (g_applied.character != 0 && (character != g_applied.character || inst != g_applied.inst)) {
        clear(character == 0 ? "left first person" : "another character");
    }
    if (inst != nullptr && g_applied.character == 0) {
        apply(character, inst);
    }

    if (character != 0) w.fp_frames++;
    if (!g_applied.hidden.empty()) {
        w.hidden_frames++;
        if (g_applied.hidden.size() > w.max_hidden) w.max_hidden = (uint32_t)g_applied.hidden.size();
    }
    log_window();
}

void report_window() { g_window.request(); }

} // namespace mc2vr::head_hide
