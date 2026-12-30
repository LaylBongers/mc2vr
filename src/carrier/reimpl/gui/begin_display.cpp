// GuiRenderer_BeginDisplay — see begin_display.hpp.

#include "reimpl/gui/begin_display.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

#include "debug/build_census.hpp"
#include "game/gui.hpp"
#include "game/pg_primitive.hpp"
#include "game/render_cmd.hpp"
#include "game/render_shell.hpp"
#include "game/view_context.hpp"
#include "reimpl/render/scratch_stream.hpp"
#include "vr/hud.hpp"

namespace mc2vr::reimpl {

namespace {

using namespace game;

static_assert(offsetof(RenderShell, views) + offsetof(ViewContext, vpX) == 0x20 &&
              offsetof(RenderShell, views) + offsetof(ViewContext, vpY) == 0x24 &&
              offsetof(RenderShell, views) + offsetof(ViewContext, vpW) == 0x28 &&
              offsetof(RenderShell, views) + offsetof(ViewContext, vpH) == 0x2c);
static_assert(D3DRS_BLENDOP == 0xab && D3DRS_SRCBLEND == 0x13 && D3DRS_DESTBLEND == 0x14);

// Return address of the original's PgPrimitiveScratchRecord_Submit call
// (0x004af45b -> 0x004af460, inside MC2_GUI_RENDERER_CODE_LO..HI): used by
// debug_build_census / debug_gui_census to classify the setup record as GUI.
constexpr uint32_t kRetSubmit = 0x004af460u;

// Scaleform GTL::garray<uint32_t>::Clear (inlined GArray_Clear 0x00809ee0 +
// stolen-instruction gate 0x0049a409 `mov dword ptr [esi+4], 0`).
void clear_blend_stack(GArrayU32 &arr)
{
    const uint32_t pc = arr.policyCap;
    const uint32_t policy = pc >> 30;
    arr.size = 0;
    if (policy != 0) {
        if ((policy & 2u) != 0 && (pc & 0x3fffffffu) != 0) {
            return;
        }
        if ((policy & 1u) != 0) {
            return;
        }
    }
    arr.policyCap = pc & 0xc0000000u;
    if (arr.data != nullptr) {
        GAllocator_Free(g_GAllocator::get(), arr.data);
    }
    arr.data = nullptr;
}

// Appends the three blend render-state commands for `mode` to the scratch
// command buffer (inlined GuiRenderer_ApplyBlendMode 0x004af650 +
// stolen-instruction gate 0x00509846).
void emit_blend_mode(uint32_t mode)
{
    if (mode >= 15u) {
        mode = 0u;
    }
    const GuiBlendState &b = g_GuiBlendTable::at(mode);
    uint32_t *const cmds = g_ScratchCmdBase::get();
    const uint32_t n = g_ScratchCmdNext::get();
    cmds[n + 0] = static_cast<uint32_t>(RenderCmdOp::SetRenderState);
    cmds[n + 1] = D3DRS_BLENDOP;
    cmds[n + 2] = b.blendOp;
    cmds[n + 3] = static_cast<uint32_t>(RenderCmdOp::SetRenderState);
    cmds[n + 4] = D3DRS_SRCBLEND;
    cmds[n + 5] = b.srcBlend;
    cmds[n + 6] = static_cast<uint32_t>(RenderCmdOp::SetRenderState);
    cmds[n + 7] = D3DRS_DESTBLEND;
    cmds[n + 8] = b.destBlend;
    g_ScratchCmdNext::set(n + 9u);
}

}  // namespace

void GuiRenderer_BeginDisplay(GuiRenderer *self, uint32_t bg, const GViewport *vp, float x0, float x1, float y0,
                              float y1)
{
    build_census::on_gui_begin_display(self, bg, reinterpret_cast<const int32_t *>(vp), x0, x1, y0, y1);

    const RenderShell *const shell = render_shell_b();

    // ---- frame extents and current view rect 0x004aefde..0x004af059 ----
    self->frameW = std::fabs(x1 - x0);
    self->frameH = std::fabs(y1 - y0);

    const ViewContext &view = shell->views[shell->curView].ctx;
    if (hud::layout_16x9()) {
        // VR (retired MC2_BEGINDISPLAY_VIEWRECT MidHook @ 0x004af05a): the
        // display rect copied into the renderer is the HUD layer's fixed 16:9 screen.
        self->viewRect[0] = 0;
        self->viewRect[1] = 0;
        self->viewRect[2] = static_cast<int32_t>(hud::kLayoutW);
        self->viewRect[3] = static_cast<int32_t>(hud::kLayoutH);
    } else {
        self->viewRect[0] = view.vpX;
        self->viewRect[1] = view.vpY;
        self->viewRect[2] = view.vpW;
        self->viewRect[3] = view.vpH;
    }

    // ---- 2D ortho frame matrix 0x004af05a..0x004af1a9 ----
    const float dx = x1 - x0;
    const float dy = y1 - y0;
    if (shell->aspectMode == 3 && vp->width == self->viewRect[2]) {
        const float inset = ((shell->fovAspect - shell->tanHScale) / shell->fovAspect) * dx * 0.5f;
        const float inv_w = 1.0f / ((x1 - inset) - (inset + x0));
        self->viewMatrix[0][1] = 0.0f;
        self->viewMatrix[1][0] = 0.0f;
        self->viewMatrix[0][0] = inv_w * 2.0f;
        const float inv_h = 1.0f / (y1 - y0);
        self->viewMatrix[1][1] = inv_h * -2.0f;
        self->viewMatrix[0][2] = -0.0f - (x0 + x1) * inv_w;
        self->viewMatrix[1][2] = (y0 + y1) * inv_h;
    } else {
        const float sx = 2.0f / dx;
        const float sy = -2.0f / dy;
        self->viewMatrix[0][1] = 0.0f;
        self->viewMatrix[1][0] = 0.0f;
        self->viewMatrix[0][0] = sx;
        self->viewMatrix[1][1] = sy;
        self->viewMatrix[0][2] = -1.0f - sx * x0;
        self->viewMatrix[1][2] = 1.0f - sy * y0;
    }

    // ---- compose with userMatrix (viewMatrix = userMatrix * viewMatrix) 0x004af1aa..0x004af2d6 ----
    const float u00 = self->userMatrix[0][0];
    const float u01 = self->userMatrix[0][1];
    const float u02 = self->userMatrix[0][2];
    const float u10 = self->userMatrix[1][0];
    const float u11 = self->userMatrix[1][1];
    const float u12 = self->userMatrix[1][2];

    const float m00 = self->viewMatrix[0][0];
    const float m01 = self->viewMatrix[0][1];
    const float m02 = self->viewMatrix[0][2];
    const float m10 = self->viewMatrix[1][0];
    const float m11 = self->viewMatrix[1][1];
    const float m12 = self->viewMatrix[1][2];

    self->viewMatrix[0][0] = m00 * u00 + m10 * u01;
    self->viewMatrix[0][1] = m01 * u00 + m11 * u01;
    self->viewMatrix[0][2] = (m02 * u00 + m12 * u01) + u02;
    self->viewMatrix[1][0] = m00 * u10 + m10 * u11;
    self->viewMatrix[1][1] = m11 * u11 + m01 * u10;
    self->viewMatrix[1][2] = (m02 * u10 + m12 * u11) + u12;

    // ---- blend-mode stack clear & reserve 0x004af2da..0x004af345 ----
    if (self->blendStack.size > 0) {
        clear_blend_stack(self->blendStack);
        const uint32_t pc = self->blendStack.policyCap;
        const uint32_t policy = pc >> 30;
        const uint32_t cap = pc & 0x3fffffffu;
        if (policy == 0 || (policy & 2u) == 0 || cap <= 0x10u) {
            self->blendStack.policyCap = (pc & 0xc0000000u) | 0x10u;
            void *const heap = g_GAllocator::get();
            if (self->blendStack.data != nullptr) {
                self->blendStack.data =
                    static_cast<uint32_t *>(GAllocator_Realloc(heap, self->blendStack.data, 0x40u));
            } else {
                void *const mem = GAllocator_Alloc(heap, 0x40u);
                self->blendStack.data = static_cast<uint32_t *>(mem);
                std::memset(mem, 0, 0x40u);
            }
        }
    }

    // ---- reset blend & renderer state 0x004af346..0x004af37e ----
    self->blendMode = 0;
    emit_blend_mode(0);

    self->state1a4 = 0;
    self->state1a8 = 0;
    self->flag1ac = 0;
    self->flag1ad = 0;
    self->state1b0 = 0;

    // ---- setup draw record (op-8 SetScreenConstants) 0x004af37f..0x004af477 ----
    PgPrimitive &sc = *g_ScratchPrimitive::ptr();
    sc.viewId = static_cast<uint16_t>(sc.viewId + 1);

    {
        ScratchStream s;
        s.viewport(vp->left, vp->top, vp->width, vp->height, 0.0f, 1.0f);
        sc.cmdStream = s.end();
    }

    sc.techniqueIdx = 0x100;
    sc.vertexShader = nullptr;
    sc.envIdx = 0;

    PgMaterial_BindScratchAndViewType(g_RenderShellPtr::get()->viewportMaterial);

    const uint16_t depth_seq = g_GuiDepthCounter::get();
    PgPrimitive_SetDepthKey(1023.0f / static_cast<float>(depth_seq));
    g_GuiDepthCounter::set(static_cast<uint16_t>(depth_seq + 1));

    build_census::set_emitter_override(kRetSubmit);
    PgPrimitiveScratchRecord_Submit(0, 0, 0xffff, 0, 0, 0, 0, sc.materialIdx);
    build_census::set_emitter_override(0);

    sc.viewId = static_cast<uint16_t>(sc.viewId + 1);
    sc.cmdStream = nullptr;
}

}  // namespace mc2vr::reimpl
