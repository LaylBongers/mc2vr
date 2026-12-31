// RenderCmd_ExecuteStream — see render_cmd.hpp.
//
// Handler by handler as in the original's jump table (0x856d40). Deviations:
//   - an opcode > 26 stops the stream and is logged, instead of spinning
//     forever;
//   - op 8 passes its floats as bits; the original moves a6 through x87,
//     which would quiet a signaling-NaN payload;
//   - leftover registers from earlier handlers are not passed on (they only
//     reach failure-logging paths: Dx9_CheckHResult,
//     RenderCmd_StretchRectFromGlobal).

#include "reimpl/render/render_cmd.hpp"
#include "reimpl/render/shadow_surfaces.hpp"

#include <algorithm>
#include <cmath>

#include "game/dx9.hpp"
#include "game/pg_primitive.hpp"
#include "game/render_cmd.hpp"
#include "game/render_shell.hpp"
#include "debug/render_dump.hpp"
#include "log.hpp"
#include "vr/atlas_once.hpp"
#include "vr/gui_layer_targets.hpp"
#include "vr/satellite_feed.hpp"
#include "vr/view_rewrite.hpp"

namespace mc2vr::reimpl {

using namespace game;

namespace {

template <class Cmd>
const Cmd &as(const uint32_t *c)
{
    return *reinterpret_cast<const Cmd *>(c);
}

} // namespace

void RenderCmd_ExecuteStream(const uint32_t *stream, void *vs_ctx, void *ps_ctx)
{
    if (stream == nullptr || stream == g_LastExecuteStream::get()) {
        return;
    }
    g_LastExecuteStream::set(stream);

    for (const uint32_t *c = stream;; ) {
        render::on_render_command(c);  // debug tap
        if (c[0] >= kRenderCmdOpCount) {
            static int logged = 0;
            if (logged < 8) {
                logged++;
                MC2VR_LOG("reimpl: RenderCmd_ExecuteStream: bad opcode %u at %p (stream %p) — stream stopped "
                          "(the original would hang)",
                          (unsigned)c[0], (const void *)c, (const void *)stream);
            }
            return;
        }
        atlas_once::on_stream_op(c[0]);  // VR: pass 1 checks the shadow-atlas span's commands
        const auto op = static_cast<RenderCmdOp>(c[0]);
        switch (op) {
        case RenderCmdOp::End:
            return;

        case RenderCmdOp::SetRenderState: {
            const auto &cmd = as<rcmd::SetRenderState>(c);
            Dx9_SetRenderState(cmd.state, cmd.value);
            RenderCmd_ResetPassState();
            break;
        }
        case RenderCmdOp::SetVSConstants: {
            const auto &cmd = as<rcmd::SetShaderConstants>(c);
            // VR: the clouds sky matrices per eye (docs/view_rewrite.md).
            const float *data = view_rewrite::on_record_vs_constant(cmd.start_reg, cmd.data, cmd.vec4_count);
            Dx9_SetVertexShaderConstantF_Direct(cmd.start_reg, data, cmd.vec4_count);
            break;
        }
        case RenderCmdOp::SetPSConstants: {
            const auto &cmd = as<rcmd::SetShaderConstants>(c);
            // VR: the projected shadow's ViewToLocal per eye (docs/view_rewrite.md).
            const float *data = view_rewrite::on_record_ps_constant(cmd.start_reg, cmd.data, cmd.vec4_count);
            Dx9_SetPixelShaderConstantF_Direct(cmd.start_reg, data, cmd.vec4_count);
            break;
        }
        case RenderCmdOp::BindVertexTexture: {
            const auto &cmd = as<rcmd::BindVertexTexture>(c);
            RenderShell_BindViewTexture(g_RenderShellPtr::get(), D3DVERTEXTEXTURESAMPLER0 + cmd.slot, cmd.view);
            break;
        }
        case RenderCmdOp::SetStreamSource: {
            const auto &cmd = as<rcmd::SetStreamSource>(c);
            if (cmd.buffer != nullptr) {
                Dx9_SetStreamSource(cmd.stream, cmd.buffer, cmd.stream, 0);
            } else {
                Dx9_SetStreamSourceNull(cmd.stream, 0, cmd.stream, 0, 0);
            }
            break;
        }
        case RenderCmdOp::SetRenderTargetAndDepth: {
            if (satellite_feed::is_submitting()) break;
            const auto &cmd = as<rcmd::SetRenderTargetAndDepth>(c);
            Dx9_SetRenderTarget(0, cmd.color0);
            Dx9_SetDepthStencilSurface(cmd.depth, 0);
            break;
        }
        case RenderCmdOp::SetRenderTarget: {
            if (satellite_feed::is_submitting()) break;
            const auto &cmd = as<rcmd::SetRenderTarget>(c);
            Dx9_SetRenderTarget(cmd.index, cmd.surface);
            break;
        }
        case RenderCmdOp::SetScreenConstants: {
            const auto &cmd = as<rcmd::SetScreenConstants>(c);
            if (satellite_feed::is_submitting()) {
                // VR: keep the 640x360 satellite target's viewport & screen constants.
                RenderCmd_SetScreenConstants(0, 0, satellite_feed::kWidth, satellite_feed::kHeight, 0.0f, 1.0f, vs_ctx,
                                             ps_ctx);
                break;
            }
            const gui_layer_targets::ViewportMap *const lm = gui_layer_targets::active_viewport_map();
            if (lm != nullptr) {
                // VR: remap HUD-layout op-8 viewport (e.g. Scaleform BeginDisplay /
                // EndDisplay) into the active layer target's letterbox rect, and keep
                // Pg2D's InvViewport mapping layout pixels to the same target pixels.
                const float scale_x = (float)lm->vp_w / lm->root_w;
                const float scale_y = (float)lm->vp_h / lm->root_h;
                const float fx1 = (float)lm->vp_x + ((float)cmd.a1 - lm->root_x1) * scale_x;
                const float fy1 = (float)lm->vp_y + ((float)cmd.a2 - lm->root_y1) * scale_y;
                const float fx2 = (float)lm->vp_x + ((float)(cmd.a1 + cmd.a3) - lm->root_x1) * scale_x;
                const float fy2 = (float)lm->vp_y + ((float)(cmd.a2 + cmd.a4) - lm->root_y1) * scale_y;
                int32_t mx1 = std::max(lm->vp_x, (int32_t)std::lround(fx1));
                int32_t my1 = std::max(lm->vp_y, (int32_t)std::lround(fy1));
                int32_t mx2 = std::min(lm->vp_x + lm->vp_w, (int32_t)std::lround(fx2));
                int32_t my2 = std::min(lm->vp_y + lm->vp_h, (int32_t)std::lround(fy2));
                if (mx2 <= mx1) {
                    mx1 = lm->vp_x;
                    mx2 = lm->vp_x + 1;
                }
                if (my2 <= my1) {
                    my1 = lm->vp_y;
                    my2 = lm->vp_y + 1;
                }
                const uint32_t mw = (uint32_t)(mx2 - mx1);
                const uint32_t mh = (uint32_t)(my2 - my1);
                RenderCmd_SetScreenConstants((uint32_t)mx1, (uint32_t)my1, mw, mh, cmd.a5, cmd.a6, nullptr, nullptr);
                float *const vs = const_cast<float *>(reinterpret_cast<const float *>(g_ScreenConstsVS::ptr()));
                float *const ps = const_cast<float *>(reinterpret_cast<const float *>(g_ScreenConstsPS::ptr()));
                vs[0] = 2.0f * scale_x / (float)mw;
                vs[1] = -2.0f * scale_y / (float)mh;
                vs[2] = ((float)(lm->vp_x - mx1) - lm->root_x1 * scale_x) * (2.0f / (float)mw) - 1.0f;
                vs[3] = ((float)(lm->vp_y - my1) - lm->root_y1 * scale_y) * (-2.0f / (float)mh) + 1.0f;
                ps[0] = lm->root_w;
                ps[1] = lm->root_h;
                ps[2] = 1.0f / lm->root_w;
                ps[3] = 1.0f / lm->root_h;
                if (vs_ctx != nullptr) {
                    const auto *tech = static_cast<const Technique *>(vs_ctx);
                    if (tech->screenConsts.count != 0) {
                        Dx9_SetVertexShaderConstantF(&tech->screenConsts, g_ScreenConstsVS::ptr());
                    }
                }
                if (ps_ctx != nullptr) {
                    const auto *pass = static_cast<const EffectPass *>(ps_ctx);
                    if (pass->screenConsts.count != 0) {
                        Dx9_SetPixelShaderConstantF(&pass->screenConsts, g_ScreenConstsPS::ptr());
                    }
                }
                g_LastTechnique::set(nullptr);
                g_LastPass::set(nullptr);
            } else {
                RenderCmd_SetScreenConstants(cmd.a1, cmd.a2, cmd.a3, cmd.a4, cmd.a5, cmd.a6, vs_ctx, ps_ctx);
            }
            break;
        }
        case RenderCmdOp::SetClipPlane: {
            const auto &cmd = as<rcmd::SetClipPlane>(c);
            const uint32_t bit = 1u << (cmd.index & 31);
            uint32_t mask = g_ClipPlaneEnableMask::get();
            mask = cmd.plane != nullptr ? (mask | bit) : (mask & ~bit);
            g_ClipPlaneEnableMask::set(mask);
            Dx9_SetRenderState(D3DRS_CLIPPLANEENABLE, mask);
            if (cmd.plane != nullptr) {
                Dx9_SetClipPlaneCached(cmd.index, cmd.plane);
            }
            break;
        }
        case RenderCmdOp::ReapplyClipPlanes:
            Dx9_SetRenderState(D3DRS_CLIPPLANEENABLE, g_ClipPlaneEnableMask::get());
            break;
        case RenderCmdOp::DisableClipPlanes:  // the mask global is left as is
            Dx9_SetRenderState(D3DRS_CLIPPLANEENABLE, 0);
            break;
        case RenderCmdOp::ViewType9StretchBlit:
            if (satellite_feed::is_submitting()) break;
            RenderShell_ViewType9_StretchBlit();
            break;
        case RenderCmdOp::StretchRectFromGlobal:
            if (satellite_feed::is_submitting()) break;
            RenderCmd_StretchRectFromGlobal(as<rcmd::StretchRectFromGlobal>(c).a1);
            break;
        case RenderCmdOp::SetCullMode:
            g_PassCullMode::set(as<rcmd::SetCullMode>(c).cull_mode);
            RenderCmd_ResetPassState();
            break;
        case RenderCmdOp::Clear: {
            if (satellite_feed::is_submitting()) break;
            const auto &cmd = as<rcmd::Clear>(c);
            DWORD flags = cmd.flags;
            const gui_layer_targets::ViewportMap *const lm = gui_layer_targets::active_viewport_map();
            if (lm != nullptr && !lm->has_depth) {
                flags &= ~(D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL);
                if (flags == 0) break;
            }
            const HRESULT hr = thunk_Dx9_Clear_Direct(0, nullptr, flags, cmd.color, 1.0f, 0);
            if (Dx9_CheckHResult(hr, s_OdinWin32SourcePath::ptr(), 0x9a7)) {
                RenderCmd_DumpTargets_Debug(hr);
            }
            break;
        }
        case RenderCmdOp::BeginSurfacePass: {
            if (satellite_feed::is_submitting()) break;
            const auto &cmd = as<rcmd::SurfacePass>(c);
            if (cmd.gate == 1 || cmd.gate == 2) {
                atlas_once::on_surface_begin(cmd.a3);  // VR: the atlas span (pass 1 only renders it)
                reimpl::RenderCmd_BeginSurfacePass(cmd.a1, cmd.a2, cmd.a3);  // reimplemented (atlas size)
            }
            break;
        }
        case RenderCmdOp::EndSurfacePass: {
            if (satellite_feed::is_submitting()) break;
            const auto &cmd = as<rcmd::SurfacePass>(c);
            if (cmd.gate == 1 || cmd.gate == 2) {
                atlas_once::on_surface_end(cmd.a1, cmd.a2, cmd.a3);  // VR: the atlas span's end
                RenderCmd_EndSurfacePass(cmd.a1, cmd.a2, cmd.a3);
            }
            break;
        }
        case RenderCmdOp::BindTextureAndSamplers:
            RenderCmd_BindTextureAndSamplers();
            break;
        case RenderCmdOp::Nop:
            break;
        case RenderCmdOp::BindViewTexture: {
            const auto &cmd = as<rcmd::BindViewTexture>(c);
            RenderShell_BindViewTexture(g_RenderShellPtr::get(), cmd.slot, cmd.view);
            break;
        }
        case RenderCmdOp::Op21:
            Dx9_ClearTexture(as<rcmd::Op21>(c).a1);
            break;
        case RenderCmdOp::StretchRect: {
            if (satellite_feed::is_submitting()) break;
            const auto &cmd = as<rcmd::StretchRect>(c);
            IDirect3DDevice9 *device = GetD3DDevice();
            const HRESULT hr = Device_StretchRect(device, cmd.src, nullptr, cmd.dst, nullptr, D3DTEXF_NONE);
            Dx9_CheckHResult(hr, s_OdinWin32SourcePath::ptr(), 0xa83);  // result unused
            break;
        }
        case RenderCmdOp::VmOp23: {
            const auto &cmd = as<rcmd::VmOp23>(c);
            thunk_FUN_0256af90(cmd.a1, cmd.a1 - 1, cmd.obj[4], cmd.a2);
            break;
        }
        case RenderCmdOp::UnbindTextureStage: {
            const uint32_t stage = as<rcmd::UnbindTextureStage>(c).stage;
            Dx9_SetTexture(stage + 0xff, stage, nullptr);
            Dx9_SetRenderState(D3DRS_POINTSIZE, 0x71ff0050u | (stage & 0xf));
            break;
        }
        case RenderCmdOp::BeginHalfRes: {
            if (satellite_feed::is_submitting()) break;
            const bool begin = g_CurViewType::get() == 8;
            g_HalfResPassAllowed::set(1);
            if (begin) {
                RenderShell_BeginHalfResPass();
                g_HalfResPassActive::set(1);
            }
            break;
        }
        case RenderCmdOp::EndHalfRes:
            if (satellite_feed::is_submitting()) break;
            g_HalfResPassAllowed::set(0);
            break;
        }
        c += kRenderCmdSize[c[0]];
    }
}

} // namespace mc2vr::reimpl
