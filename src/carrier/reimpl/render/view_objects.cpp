// ViewObjects_DrawAndEmitOcclusionBoxes / ObjectOcclusionQueries_PollAndMarkVisible
// — see view_objects.hpp. The fix is marked "Fix:".

#include "reimpl/render/view_objects.hpp"

#include <windows.h>
#include <d3d9.h>

#include <atomic>
#include <cstdint>

#include "debug/occlusion_off.hpp"
#include "game/dx9.hpp"
#include "game/pg_primitive.hpp"
#include "game/render_shell.hpp"
#include "game/scene_objects.hpp"
#include "log.hpp"
#include "reimpl/render/mesh_batch.hpp"
#include "vr/satellite_feed.hpp"

namespace mc2vr::reimpl {

namespace {

using namespace game;

std::atomic<uint32_t> g_obj_drawn{0}, g_obj_hidden{0};
// Objects the pre-pass drew whose cull mask the scene pass then rejects:
// depth without colour, if it ever happens (to decide whether the pre-pass
// needs the mask test too; docs/occluder_boxes.md).
std::atomic<uint32_t> g_mask_mismatch{0};

// The poll (0x00468c42-0x00468cab): stamps the object visible this frame
// unless its oldest query finished with 0 pixels. No query id, occlusion
// queries off, or no answer yet all count as visible.
void poll_occlusion(RenderObject *obj, uint32_t frame)
{
    const uint32_t id = obj->queryIds[obj->queryRead];
    bool visible = true;
    if (id != kNoQueryId && ((lti_renderer()->flags >> 4) & 1) != 0) {
        IDirect3DQuery9 *const q = g_OcclusionQueryArray::get()[id];
        DWORD pixels = 0;
        visible = q->GetData(&pixels, sizeof(pixels), D3DGETDATA_FLUSH) != S_OK || pixels != 0;
    }
    if (visible) {
        obj->lastVisibleFrame = frame;
    }
}

// 0x00468cb1-0x00468cbc (unsigned: a stamp from the future counts as stale).
bool occlusion_visible(const RenderObject *obj, uint32_t frame)
{
    return frame - obj->lastVisibleFrame <= kOcclusionHysteresisFrames;
}

} // namespace

void ViewObjects_DrawAndEmitOcclusionBoxes(Scene *scene, RenderObject **objects, int32_t count)
{
    // VR: satellite offscreen view skips depth prepass and occlusion queries so it
    // never polls, stamps, or overwrites views[1]'s occlusion-query history.
    if (satellite_feed::is_building()) {
        return;
    }
    const uint32_t frame = render_shell_b()->frame;
    const bool boxes = !occlusion_off::boxes_off();
    for (int32_t i = 0; i < count; i++) {
        RenderObject *const obj = objects[i];
        // Fix: the poll, moved here from the scene pass.
        poll_occlusion(obj, frame);
        if (obj->alpha > kDepthPrepassAlpha) {
            // Fix: only what the scene pass will draw.
            if (occlusion_visible(obj, frame)) {
                RenderObject_EmitDepthPrepass(obj, scene);
                g_obj_drawn.fetch_add(1, std::memory_order_relaxed);
            } else {
                g_obj_hidden.fetch_add(1, std::memory_order_relaxed);
            }
        }
        if (((obj->flags12 >> 2) & 1) != 0 && boxes) {
            OcclusionBox_EmitPrimRecord(obj);
        }
    }
    FUN_004a3ea0();
    for (int32_t i = 0; i < scene->boxObjectCount; i++) {
        if (boxes) {
            OcclusionBox_EmitPrimRecord(scene->boxObjects[i]);
        }
    }
}

void ObjectOcclusionQueries_PollAndMarkVisible(Scene *scene, RenderObject **objects, const uint32_t *masks,
                                               int32_t count)
{
    RenderShell *const shell = render_shell_b();
    const ViewContext &ctx = shell->views[shell->curView].ctx;
    const bool sat = satellite_feed::is_building();
    for (int32_t i = 0; i < count; i++) {
        RenderObject *const obj = objects[i];
        // Fix: no poll here; ViewObjects_DrawAndEmitOcclusionBoxes stamped
        // the same objects earlier in this view's build.
        // VR: satellite view bypasses views[1]'s occlusion hysteresis so objects
        // hidden from the player's eye still appear from overhead.
        if (!sat && !occlusion_visible(obj, shell->frame)) {
            continue;
        }
        if ((masks[i] & ctx.objectMasks[ctx.objectMaskIdx]) == 0) {
            if (!sat && obj->alpha > kDepthPrepassAlpha) {
                g_mask_mismatch.fetch_add(1, std::memory_order_relaxed);
            }
            continue;
        }
        RenderObject_EmitScene(obj, scene);
        if (!sat) {
            obj->flags14 |= 8;
        }
    }
}

void view_objects_report_window()
{
    const MeshBatchDepthCounts mesh = mesh_batch_depth_counts_take();
    MC2VR_LOG("depth prepass: objDrawn=%u objHidden=%u maskMismatch=%u submeshDrawn=%u submeshCulled=%u",
              g_obj_drawn.exchange(0), g_obj_hidden.exchange(0), g_mask_mismatch.exchange(0), mesh.drawn,
              mesh.culled);
}

} // namespace mc2vr::reimpl
