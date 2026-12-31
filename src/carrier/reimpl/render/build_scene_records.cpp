// RenderShell_BuildSceneRecords — see build_scene_records.hpp. Follows the
// original (0x0085ac50..0x0085ad63) step by step; deviations: VR satellite
// camera sub-view (views[2]) emitted after views[1] and views[0], and direct
// build_census taps.

#include "reimpl/render/build_scene_records.hpp"

#include <windows.h>

#include <cstdint>

#include "debug/build_census.hpp"
#include "game/pg_primitive.hpp"
#include "game/render_shell.hpp"
#include "game/view_context.hpp"
#include "reimpl/render/build_camera_constants.hpp"
#include "vr/satellite_designator.hpp"
#include "vr/satellite_feed.hpp"

namespace mc2vr::reimpl {

namespace {

using namespace game;

void emit_satellite_view(RenderShell *shell)
{
    if (!satellite_designator::slot1_entry_ready()) return;
    if (shell->viewCount > 2 || shell->views[1].ctx.postChain == 0 || shell->reflectionFlag == nullptr) return;
    if (g_GlobalCamCtx::get() == nullptr) return;
    if (g_PrimWriteCount::get() + 64 >= kPrimitivesPerBuffer) return;

    void *const slot1 = satellite_designator::slot1_record();
    if (slot1 == nullptr) return;

    const uint16_t saved_cur_view = shell->curView;
    const uint8_t saved_shadows = g_ShadowsEnabled::get();

    // Configure unused split-view slot views[2] for the 640x360 16:9 overhead
    // satellite camera (g_CameraTable slot 1, CamPda). postChain = 0 disables
    // water reflection (FUN_00486460 / FUN_00483070), bloom, and HUD.
    ViewContext &v2 = shell->views[2].ctx;
    v2.vpX = 0;
    v2.vpY = 0;
    v2.vpW = (int32_t)satellite_feed::kWidth;
    v2.vpH = (int32_t)satellite_feed::kHeight;
    v2.vpUnscaled = 0;
    v2.uiScale = (float)satellite_feed::kHeight / 480.0f;
    v2.camera = reinterpret_cast<uint32_t *>(slot1);
    v2.postChain = 0;

    shell->curView = 2;

    PgPrimitive &scratch = *g_ScratchPrimitive::ptr();
    scratch.viewId = (uint16_t)(scratch.viewId + 1);
    scratch.cmdStream = nullptr;

    const uint32_t first = g_PrimWriteCount::get();
    satellite_feed::set_building(true);
    g_ShadowsEnabled::set(0);  // skip shadow frustum query & 4 cascade caster passes

    ViewContext_BuildCameraConstants(&v2);
    // Zero shadow range so GlobalLightData_Build emits fade <= 0 (sun_visibility = 1.0):
    // avoids sampling views[1]'s main-eye shadow atlas with mismatched cascade matrices.
    v2.frustumShadow.farZ = 0.0f;

    Scene_EmitViewPrimitives(const_cast<uint8_t *>(shell->reflectionFlag));

    g_ShadowsEnabled::set(saved_shadows);
    satellite_feed::set_building(false);
    const uint32_t end = g_PrimWriteCount::get();

    scratch.viewId = (uint16_t)(scratch.viewId + 1);
    scratch.cmdStream = nullptr;
    shell->curView = saved_cur_view;

    satellite_feed::on_built(first, end);
}

}  // namespace

void RenderShell_BuildSceneRecords(RenderShell *shell)
{
    build_census::on_build_in();

    LARGE_INTEGER t0, t1;
    QueryPerformanceCounter(&t0);

    // ---- 0x85ac66-0x85ad03: per-sub-view build loop (high -> low) ----
    for (int32_t v = (int32_t)(uint16_t)shell->viewCount - 1; v >= 0; v--) {
        shell->curView = (uint16_t)v;
        ViewContext_BuildCameraConstants(&shell->views[v].ctx);
        if (shell->listener != nullptr) {
            LtiListener_OnViewPhase(shell->listener, 0, v);
        }
        if (shell->views[v].ctx.postChain != 0 && shell->reflectionFlag != nullptr) {
            Scene_EmitViewPrimitives(const_cast<uint8_t *>(shell->reflectionFlag));
            if (shell->listener != nullptr) {
                LtiListener_OnViewPhase(shell->listener, 1, v);
            }
        }
        if (shell->listener != nullptr) {
            LtiListener_OnViewPhase(shell->listener, 2, v);
        }
    }

    // VR: offscreen overhead satellite camera pass (views[2], camera slot 1).
    emit_satellite_view(shell);

    build_census::on_build_out();

    // ---- 0x85ad04-0x85ad63: elapsed scene build ms -> g_SceneBuildMs ----
    QueryPerformanceCounter(&t1);
    const uint64_t delta = (uint64_t)(t1.QuadPart - t0.QuadPart);
    g_SceneBuildMs::set((float)((double)delta * (double)g_QpcPeriod::get() * (double)g_TimeScale::get()));
}

}  // namespace mc2vr::reimpl
