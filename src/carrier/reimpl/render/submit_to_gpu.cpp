// PgPrimitive_SubmitToGPU — see submit_to_gpu.hpp.
//
// Follows the original block by block (VA ranges in the comments). Floats are
// scalar SSE in the original (mulss/addss, no x87); the matrix keeps its
// operation order (one multiply, plus one add for row 3) so results are
// bit-identical. Deviations: none intended, besides the VR calls marked "VR:".

#include "reimpl/render/submit_to_gpu.hpp"

#include "reimpl/render/begin_submit.hpp"
#include "reimpl/render/render_cmd.hpp"
#include "reimpl/render/sky_emit.hpp"

#include <windows.h>
#include <d3d9.h>

#include <atomic>
#include <cstdint>
#include <cstring>

#include "debug/camera_census.hpp"
#include "debug/gui_census.hpp"
#include "debug/prof_gpu.hpp"
#include "game/dx9.hpp"
#include "game/lti.hpp"
#include "game/pg_primitive.hpp"
#include "game/render_cmd.hpp"
#include "game/render_shell.hpp"
#include "log.hpp"
#include "vr/view_fade.hpp"
#include "vr/adaptation.hpp"
#include "vr/atlas_once.hpp"
#include "vr/eye_replay.hpp"
#include "vr/eye_share.hpp"
#include "vr/grab_rings.hpp"
#include "vr/gui_layer_targets.hpp"
#include "vr/hud.hpp"
#include "vr/occlusion_queries.hpp"
#include "vr/reversed_z.hpp"
#include "vr/satellite_feed.hpp"
#include "vr/ui_stage.hpp"
#include "vr/world_markers.hpp"
#include "vr/view_rewrite.hpp"
#include "vr/xr_session.hpp"

namespace mc2vr::reimpl {

using namespace game;

namespace {

// Named textures bound to RenderShell view-texture slots each frame
// (64-bit name hashes; which textures they are is unknown).
struct NamedTextureBind {
    uint64_t key;
    uint32_t slot;
};
constexpr NamedTextureBind kNamedTextures[2] = {
    {0xf011157a5e84ea6dull, 0xd},
    {0xf011157a16085a8dull, 0xe},
};

void bind_named_textures()  // 0x855771-0x85586f
{
    for (const NamedTextureBind &b : kNamedTextures) {
        void *const table = g_TextureRegistry::get();
        const uint64_t key = b.key;
        EnterCriticalSection(texture_registry_lock());
        TextureRegistryEntry *const entry = HashTable_FindByHash64(table, &key);
        LeaveCriticalSection(texture_registry_lock());
        if (entry != nullptr) {
            const uint16_t kind = entry->kind;
            if (kind == 2 || kind == 4) {
                RenderShell_BindViewTexture(render_shell(), b.slot, (uint32_t)(uintptr_t)&entry->view);
            }
        }
    }
}

bool is_view_type_1_2_3_7(uint8_t vt) { return vt == 1 || vt == 2 || vt == 3 || vt == 7; }

// EffectPass.materialMatrix: 6 vec4 from the material rows and the view
// entry's scale/offset (0x855e40-0x8561b5).
void build_material_matrix(float m[6][4], const PgMaterial *mat, const ViewEntry *view)
{
    const float *s = view->scale;
    const float *o = view->offset;
    const float(*r)[4] = mat->rows;
    for (int i = 0; i < 4; i++) {
        m[0][i] = r[0][i] * s[i];
        m[1][i] = r[1][i] * s[i];
        m[4][i] = r[4][i] * s[i];
        m[2][i] = r[2][i] * s[i];
        m[3][i] = r[3][i] * s[i] + o[i];
    }
    m[2][3] = r[2][3];  // .w unscaled (0x855fb2 overwrites it)
    m[5][0] = r[5][0];
    m[5][1] = r[5][1];
    m[5][2] = r[5][2];
    m[5][3] = r[5][3] * s[3];
    if ((mat->flagsA0 >> 1) & 1) {
        const float f = m[5][3];
        for (int row = 0; row < 5; row++) {
            for (int i = 0; i < 4; i++) {
                m[row][i] = f * m[row][i];
            }
        }
    }
}

// Leaving view type vt: the teardown of its pass. RenderShell_SetViewType's
// exit switch (0x856836-0x856897; jump table 0x856984), duplicated inline by
// the frame end (0x8563c5-0x85641c; jump table 0x856480).
void exit_view_type(uint8_t vt)
{
    switch (vt) {
    case 7:
        if (!satellite_feed::is_submitting()) {
            Dx9_SetRenderTarget(0, g_RenderShellPtr::get()->rt0Surface);
        }
        Dx9_SetRenderTarget(1, nullptr);
        Dx9_SetRenderState(D3DRS_COLORWRITEENABLE, 0xf);
        [[fallthrough]];
    case 1:
    case 2:
    case 3:
        Dx9_SetRenderState(D3DRS_DEPTHBIAS, 0);
        break;
    case 8:
        if (!satellite_feed::is_submitting() && g_HalfResPassActive::get() != 0) {
            RenderShell_EndHalfResPass();
            g_HalfResPassActive::set(0);
        }
        break;
    default:
        break;
    }
}

// The draw-state cache after a view-type change (0x856940-0x85697d / 0x856421-0x85646b).
void reset_after_view_type(uint8_t vt)
{
    g_CurRTWriteMask::set(4);
    g_CurViewType::set(vt);
    g_LastMaterialIdx::set(0xffff);
    g_LastPass::set(nullptr);
    g_LastRecViewFlags::set(0xff);
    g_LastMaterialBlendMode::set(0xff);
    g_CurPassObject::set(0);
    prof_gpu::on_view_type(vt);
}

// DepthBufferCopy's clear on entering view type 1 (D3DCOLOR, ARGB). The
// original clears to 0xffffffff: R = 1 = z/w at the far plane, G = 1 = the
// blur mask. VR: reversed-Z (docs/depth_precision.md): far is z/w = 0, so
// R = 0 with G = 1.
constexpr D3DCOLOR kDepthCopyClear = 0xff00ff00u;

// Frame end for the last view type (0x8563c5-0x85646b).
void end_view_type()
{
    const uint8_t vt = g_CurViewType::get();
    if (vt == 0x0c) {
        return;  // no view type active
    }
    exit_view_type(vt);
    reset_after_view_type(0x0c);
}

// The frame's prologue; false = the original's early exits: the frame draws
// and presents nothing (boot, before the scratch record exists; a precache
// not ready). Once per frame, ahead of both passes and the OpenXR frame.
bool frame_prologue()  // 0x8556a7-0x855754
{
    if (g_NameHash_PgPrimitiveSubmitToGPU::get() == 0) {
        g_NameHash_PgPrimitiveSubmitToGPU::set(Lti_LazyNameHash(s_PgPrimitive_SubmitToGPU::ptr()));
    }
    if (g_PgPrimitiveScratchRecord::get() == 0) {
        return false;
    }
    if (g_PrecacheRequested::get() != 0) {
        if (g_PrecacheSmokeDone::get() == 0) {
            return false;
        }
        g_PrecacheStarted::set(1);
        g_PrecacheRequested::set(0);
        if (RenderShell_PrecacheLoadStep()) {
            Lti_DebugPrintf_1(s_FinishedPrecacheRender::ptr(), g_PrecacheDisplayIndex::get());
            g_PrecacheDisplayIndex::set(g_PrecacheDisplayIndex::get() + 1);
            g_SuppressPresent::set(1);
        } else {
            Lti_DebugPrintf(s_PrecacheRenderingComplete::ptr());
            g_PrecacheComplete::set(1);
            g_PrecacheDisplayIndex::set(0);
            g_PrecacheRequested::set(0);
            RenderShell_PrecacheFinish();
        }
    }
    return true;
}

// Fix (stock bug, docs/reverse_engineering/submit_to_gpu.md#stream-dedupe):
// RenderCmd_ExecuteStream skips a stream equal to the last one it ran, so the
// ranges of one mesh (one stream: the skinning palette, morph streams) upload
// once. But the records between two of them may upload their own constants
// into the same registers: a skinned VS keeps BoneMatrixArray in c0-c191,
// where a rigid VS keeps viewContextData / objectData / globalLightData /
// materialData, all re-uploaded by SubmitToGPU when the technique changes.
// The second range then draws with those as bone rows. Records sort by depth
// key, then material, so two ranges of one sub-batch can be split by another
// record. On such a technique or pass change, a stream made only of constant
// and stream-source uploads (the batch emitters' streams; idempotent) runs
// again; any other stream keeps the stock dedupe.
std::atomic<uint32_t> g_stream_reruns{0};  // this window

bool upload_only_stream(const uint32_t *c)
{
    for (;;) {
        switch (c[0]) {
        case (uint32_t)RenderCmdOp::End:
            return true;
        case (uint32_t)RenderCmdOp::SetVSConstants:
        case (uint32_t)RenderCmdOp::SetPSConstants:
        case (uint32_t)RenderCmdOp::SetStreamSource:
            c += kRenderCmdSize[c[0]];
            break;
        default:
            return false;
        }
    }
}

// VR: draw = false runs the record's state and stream without its draw
// (pass 2's luminance measure, vr/adaptation.hpp).
void submit_record(PgPrimitive *rec, bool draw = true)
{
    // ---- lookups 0x855887-0x855931 ----
    ScreenView *const screen = g_ScreenViewTable::get() + rec->screenIdx;
    uint32_t screen_fx = screen->effectPassOffset;
    if (g_ScreenEffectsEnabled::get() == 0) {
        screen_fx = 0;
    }
    const ViewEntry *const view = g_ViewTable::get() + rec->viewIdx;
    ViewContextRecord *const vctx = g_ViewContextTable::get() + rec->viewContextIdx;
    const uint8_t *const env = g_EnvTable40::get() + rec->envIdx * 0x40;
    PgMaterial *const mat = g_MaterialTable::get()[rec->materialIdx];
    EffectPass *pass = g_EffectPassTable::data()[(int16_t)(uint16_t)(mat->effectPass + (uint16_t)screen_fx)];
    Technique *const tech = rec->techniqueIdx < 0x100 ? g_TechniqueTable::data()[rec->techniqueIdx] : nullptr;
    // VR: this record's shader, so its explicit camera matrices get the
    // per-eye correction wherever in the record they are uploaded.
    view_rewrite::on_record_shader(tech != nullptr ? rec->vertexShader : nullptr);

    // ---- view change 0x855931-0x855977 ----
    if (g_LastViewId::get() != rec->viewId) {
        g_LastViewId::set(rec->viewId);
        g_LastMaterialIdx::set(0xffff);
        g_LastPass::set(nullptr);
        g_CurRTWriteMask::set(4);
        g_LastRecViewFlags::set(0xff);
        g_LastMaterialBlendMode::set(0xff);
        g_CurPassObject::set(0);
    }
    reimpl::RenderShell_SetViewType(rec->viewType);  // reimplemented (the depth copy's clear)
    // VR: the view record every copy of it is uploaded from (VS and PS
    // viewContextData, PS cameraPos): this pass's per-eye record on the main
    // pass, the game's elsewhere. After SetViewType: it binds the targets the
    // main-pass gate reads.
    const view_rewrite::ViewRecord eye_view = view_rewrite::eye_view_record(vctx);

    // ---- dirty mask 0x855981-0x8559fc (after SetViewType: it resets caches) ----
    uint32_t dirty = 0;
    if (g_LastViewContextIdx::get() != (uint16_t)rec->viewContextIdx) dirty |= 0x04;
    if (g_CurStencilMode::get() != rec->stencilMode) dirty |= 0x40;
    if (g_LastViewIdx::get() != rec->viewIdx) dirty |= 0x20;
    if (g_LastEnvIdx::get() != rec->envIdx) dirty |= 0x10;
    if (g_LastScreenIdx::get() != rec->screenIdx) dirty |= 0x02;
    if (g_LastMaterialIdx::get() != rec->materialIdx) dirty |= 0x08;
    uint32_t vs_mask = dirty;
    uint32_t ps_mask = dirty;

    IDirect3DDevice9 *dev;

    // ---- vertex side 0x8559fe-0x855bf6 ----
    if (tech != nullptr) {
        if (g_LastTechnique::get() != tech) {
            vs_mask = 0x7f;
        }
        if (g_LastVertexShader::get() != rec->vertexShader) {
            dev = lti_device();
            Device_SetVertexShader(dev, rec->vertexShader);
            g_LastVertexShader::set(rec->vertexShader);
        }
        if ((vs_mask & 0x01) && tech->screenConsts.count) {
            Dx9_SetVertexShaderConstantF(&tech->screenConsts, g_ScreenConstsVS::ptr());
        }
        if (vs_mask & 0x04) {
            if (tech->viewContextData.count) {
                view_rewrite::on_view_upload(eye_view, view_rewrite::ViewUpload::VsViewContext);
                Dx9_SetVertexShaderConstantF(&tech->viewContextData, eye_view.rec);
            }
            if (tech->atmosphere.count) Dx9_SetVertexShaderConstantF(&tech->atmosphere, vctx->atmosphereData);
            if (tech->globalLight.count) Dx9_SetVertexShaderConstantF(&tech->globalLight, vctx->globalLightData);
        }
        if ((vs_mask & 0x10) && tech->envConsts.count) {
            const void *instance = env;
            if (anchored_at_camera(tech)) {
                // VR: the sky dome and the sun sit at this pass's eye, i.e. at
                // infinity in stereo (docs/clouds.md).
                instance = view_rewrite::eye_anchored_instance(eye_view, vctx, reinterpret_cast<const float *>(env),
                                                               tech->envConsts.count);
            }
            Dx9_SetVertexShaderConstantF(&tech->envConsts, instance);
        }
        if (vs_mask & 0x08) {
            if (tech->materialConsts.count) Dx9_SetVertexShaderConstantF(&tech->materialConsts, mat->vsConsts);
            if (mat->vsConst170 != nullptr && tech->materialExtra.count) {
                Dx9_SetVertexShaderConstantF(&tech->materialExtra, mat->vsConst170);
            }
        }
        if ((vs_mask & 0x0c) && tech->atmosphereVec.count) {
            alignas(16) float v[4];
            std::memcpy(v, vctx->atmosphereData + 0x60, sizeof(v));
            if (mat->flagsA0 & 0x0e) {
                v[1] = 0.0f;
            }
            dev = lti_device();
            Device_SetVertexShaderConstantF(dev, tech->atmosphereVec.start_reg, v, tech->atmosphereVec.count);
        }
        if (rec->vsConstData != nullptr && tech->recordConsts.count) {
            dev = lti_device();
            Device_SetVertexShaderConstantF(dev, tech->recordConsts.start_reg, rec->vsConstData,
                                            rec->vsConstCount * 3);
        }
    }

    // ---- pass pick 0x855bf8-0x855c75 (on the raw mask: screen | material) ----
    if (dirty & 0x0a) {
        const uint8_t vt = g_CurViewType::get();
        if (is_view_type_1_2_3_7(vt)) {
            pass = RenderShell_PickPass_1_3_7(rec->viewType, mat);
        } else if (vt == 0 || vt == 4) {
            pass = RenderShell_PickPass_0_4(mat);
        } else {
            pass = RenderShell_PickPass_Material(mat, screen_fx);
        }
        if (g_LastPass::get() != pass) {
            ps_mask = 0x7f;
        }
        if (pass != nullptr && pass->viewContextData.count) {
            view_rewrite::on_view_upload(eye_view, view_rewrite::ViewUpload::PsViewContext);
            Dx9_SetPixelShaderConstantF(&pass->viewContextData, eye_view.rec);
        }
    }

    // ---- RT write mask 0x855c7a-0x855ce1 ----
    if (!is_view_type_1_2_3_7(g_CurViewType::get())) {
        const uint8_t m = rec->rtWriteMask;
        const uint8_t c = g_CurRTWriteMask::get();
        if (m != c) {
            const uint32_t changed = (uint32_t)m ^ (uint32_t)c;
            if (changed & 5) Dx9_SetRenderState(D3DRS_COLORWRITEENABLE, (m & 1) ? 0 : 0xf);
            if (changed & 6) Dx9_SetRenderState(D3DRS_ZWRITEENABLE, (~(uint32_t)(rec->rtWriteMask >> 1)) & 1);
            g_CurRTWriteMask::set(rec->rtWriteMask);
        }
    }

    // ---- stencil 0x855ce6-0x855d75 ----
    if (rec->stencilMode != g_CurStencilMode::get()) {
        g_CurStencilMode::set(rec->stencilMode);
        if (rec->stencilMode == 1) {
            Dx9_SetRenderState(D3DRS_STENCILENABLE, 1);
            Dx9_SetRenderState(D3DRS_STENCILFUNC, D3DCMP_ALWAYS);
            Dx9_SetRenderState(D3DRS_STENCILPASS, D3DSTENCILOP_REPLACE);
            Dx9_SetRenderState(D3DRS_STENCILZFAIL, D3DSTENCILOP_KEEP);
            Dx9_SetRenderState(D3DRS_STENCILREF, g_CurStencilMode::get());
            Dx9_SetRenderState(D3DRS_STENCILWRITEMASK, g_CurStencilMode::get());
        } else {
            Dx9_SetRenderState(D3DRS_STENCILENABLE, 0);
            Dx9_SetRenderState(D3DRS_STENCILFUNC, D3DCMP_ALWAYS);
            Dx9_SetRenderState(D3DRS_STENCILPASS, D3DSTENCILOP_KEEP);
            Dx9_SetRenderState(D3DRS_STENCILZFAIL, D3DSTENCILOP_KEEP);
            Dx9_SetRenderState(D3DRS_STENCILWRITEMASK, 0xff);
        }
    }

    // ---- pixel side 0x855d78-0x8562af ----
    if (pass != nullptr) {
        if ((ps_mask & 0x40) && pass->blurAndTint.count) {
            alignas(16) float c[4] = {0.0f, 0.0f, 0.0f, 0.0f};
            if (rec->stencilMode != 2 && g_RenderCfg_MotionBlur::get() != 0) {
                c[0] = 1.0f;
            }
            dev = lti_device();
            Device_SetPixelShaderConstantF(dev, pass->blurAndTint.start_reg, c, pass->blurAndTint.count);
        }
        if (ps_mask & 0x28) {
            if (rec->viewIdx == 1) {
                if (pass->materialMatrix.count) Dx9_SetPixelShaderConstantF(&pass->materialMatrix, mat);
            } else {
                alignas(16) float m[6][4];
                build_material_matrix(m, mat, view);
                if (pass->materialMatrix.count) Dx9_SetPixelShaderConstantF(&pass->materialMatrix, m);
            }
            if (mat->psConst178 != nullptr && pass->materialExtra.count) {
                Dx9_SetPixelShaderConstantF(&pass->materialExtra, mat->psConst178);
            }
        }
        if (ps_mask & 0x02) {
            // The B uploads are not count-gated; only their F partner is.
            if (pass->screenConstsA.count) {
                Dx9_SetPixelShaderConstantF(&pass->screenConstsA, screen->constsA);
                Dx9_SetPixelShaderConstantB(&pass->screenBoolsA, screen->boolsA);
            }
            if (pass->screenConstsB.count) {
                Dx9_SetPixelShaderConstantF(&pass->screenConstsB, screen->constsB);
                Dx9_SetPixelShaderConstantB(&pass->screenBoolsB, screen->boolsB);
            }
        }
        if (ps_mask & 0x04) {
            if (pass->globalLight.count) Dx9_SetPixelShaderConstantF(&pass->globalLight, vctx->globalLightData);
            if (pass->cameraPos.count) {
                view_rewrite::on_view_upload(eye_view, view_rewrite::ViewUpload::PsCameraPos);
                Dx9_SetPixelShaderConstantF(&pass->cameraPos, eye_view.rec->cameraPos);
            }
        }
        if ((ps_mask & 0x01) && pass->screenConsts.count) {
            Dx9_SetPixelShaderConstantF(&pass->screenConsts, g_ScreenConstsPS::ptr());
        }
    }

    // ---- command stream + draw 0x8562b4-0x856354 ----
    // Fix: the stream again after another technique's or pass's constants
    // (g_stream_reruns, above). g_LastTechnique / g_LastPass still hold the
    // previous record's here.
    if (rec->cmdStream != nullptr && rec->cmdStream == g_LastExecuteStream::get() &&
        (g_LastTechnique::get() != tech || g_LastPass::get() != pass) && upload_only_stream(rec->cmdStream)) {
        g_LastExecuteStream::set(nullptr);
        g_stream_reruns.fetch_add(1, std::memory_order_relaxed);
    }
    reimpl::RenderCmd_ExecuteStream(rec->cmdStream, tech, pass);
    // VR: a world marker's quad placed for this eye (vr/world_markers.hpp).
    const bool marker = world_markers::before_draw((uint32_t)(rec - g_PrimitiveBase::get()), rec, tech);
    if (draw && tech != nullptr && camera_census::on_draw(rec, tech, pass)) {  // debug tap (true unless a debug skip)
        RenderShell_BindRecordStreams(rec);
        if (g_LastGeometry::get() != rec->geometryObj) {
            if (rec->geometryObj != nullptr) {
                IDirect3DIndexBuffer9 *const indices = rec->geometryObj->indices;
                dev = lti_device();
                Device_SetIndices(dev, indices);
            }
            g_LastGeometry::set(rec->geometryObj);
        }
        reversed_z::on_record_draw(g_CurViewType::get());  // counters, misses (and the depth census tap)
        atlas_once::on_draw(g_CurViewType::get());  // pass 1: the atlas span's draws must hit the atlas
        if (g_CurViewType::get() == 4) {
            // Occlusion pass: drawn only inside a query, and not at all when
            // queries are off. (No NULL check on g_LtiRenderer, as in the original.)
            // VR: the ring entry is a per-eye pair; Issue goes to this pass's
            // eye. A box without a ring id (0xffff: the carrier ring was full)
            // is not drawn: it has no query (vr/occlusion_queries.hpp).
            const uint32_t flags = lti_renderer()->flags;
            if (((flags >> 4) & 1) && rec->objIdx < occlusion_queries::kRingSize) {
                occlusion_queries::on_box_draw(tech->viewContextData.count);  // diagnostic
                IDirect3DQuery9 *const q = g_OcclusionQueryArray::get()[rec->objIdx];
                Query_Issue(q, D3DISSUE_BEGIN);
                RenderShell_DrawRecordPrimitives(rec);
                Query_Issue(q, D3DISSUE_END);
            }
        } else {
            RenderShell_DrawRecordPrimitives(rec);
        }
    }

    if (marker) {
        world_markers::after_draw(rec, tech);
    }

    // ---- cache update 0x856359-0x8563a9 (the original's store order) ----
    g_LastScreenIdx::set(rec->screenIdx);
    g_LastViewContextIdx::set(rec->viewContextIdx);
    g_LastMaterialIdx::set(rec->materialIdx);
    g_LastEnvIdx::set(rec->envIdx);
    g_LastViewIdx::set(rec->viewIdx);
    g_LastTechnique::set(tech);
    g_LastPass::set(pass);
}

} // namespace

void RenderShell_SetViewType(uint32_t view_type)
{
    const uint8_t cur = g_CurViewType::get();
    if (cur == view_type) {
        return;
    }
    const bool sat = satellite_feed::is_submitting();
    exit_view_type(cur);
    switch (view_type) {
    case 1:  // the depth prepass into DepthBufferCopy
        Dx9_SetRenderState(D3DRS_ALPHABLENDENABLE, 0);
        if (!sat) {
            Dx9_SetRenderTarget(0, render_shell()->depthCopySurface);
            Dx9_SetRenderState(D3DRS_COLORWRITEENABLE, 0xf);
            thunk_Dx9_Clear_Direct(0, nullptr, D3DCLEAR_TARGET, kDepthCopyClear, 1.0f, 0);
        }
        break;
    case 5:
    case 6:
        Dx9_SetRenderState(D3DRS_ALPHABLENDENABLE, 0);
        break;
    case 7:
        Dx9_SetRenderTarget(1, nullptr);
        break;
    case 8:
        Dx9_SetRenderState(D3DRS_ALPHABLENDENABLE, 1);
        if (!sat && g_HalfResPassAllowed::get() != 0 && g_HalfResPassActive::get() == 0) {
            RenderShell_BeginHalfResPass();
            g_HalfResPassActive::set(1);
        }
        break;
    case 9:
        if (!sat) {
            RenderShell_ViewType9_StretchBlit();
        }
        break;
    default:
        break;
    }
    reset_after_view_type((uint8_t)view_type);
}

namespace {

// The frame start's state reset and binds (0x85575d-0x85586f).
void frame_start()
{
    g_SuppressPresent::set(0);
    RenderShell_ResetDrawStateCache(reinterpret_cast<void *>(kDrawStateCacheBlock));
    g_LastRecViewFlags::set(0xff);
    g_LastMaterialBlendMode::set(0xff);
    g_CurPassObject::set(0);
    DAT_01163764::set(0);
    DAT_011697c8::set(0);
    DAT_0116376c::set(0);
    DAT_011697c0::set(0);
    DAT_00ff36fc::set(0);
    bind_named_textures();
}

// VR: the widget layers' records are GUI records (view type 8). Entered as
// SetViewType(8) does, but without its half-res pass, which would bind its own
// target over the layer's (vr/gui_layer_targets.hpp).
void enter_layer_view_type()
{
    const uint8_t cur = g_CurViewType::get();
    if (cur == 8) return;
    exit_view_type(cur);
    Dx9_SetRenderState(D3DRS_ALPHABLENDENABLE, 1);
    reset_after_view_type(8);
}

void submit_layer_record(uint32_t index)
{
    submit_record(g_PrimitiveBase::get() + index);
}

void submit_satellite_record(uint32_t index)
{
    submit_record(g_PrimitiveBase::get() + index);
}

// The HUD records of pass 1, drawn after the walk into the HUD layer.
constexpr uint32_t kMaxHudRecords = 1024;
uint16_t g_hud_records[kMaxHudRecords];

// One submission pass: the original function's body. VR: on headset frames
// the widget layers' records (vr/gui_layer_targets.hpp) leave the walk and
// are drawn into their targets before it, in pass 1; the HUD records
// (vr/hud.hpp) leave the walk; pass 1 draws them once into the HUD layer
// afterwards, pass 2 skips them; each eye then gets the layer
// composited. The eye adaptation runs in pass 1 only (vr/adaptation.hpp):
// pass 2 skips the adaptation record and the luminance measure's draws.
// The shadow atlas renders in pass 1 only (vr/atlas_once.hpp): pass 2 skips
// pass 1's atlas span and its receivers sample what pass 1 left.
void submit_pass(uint32_t pass)
{
    g_InRenderFrame::set(1);
    atlas_once::begin_walk(pass);  // before BeginSubmit: pass 1 resets the frame's verdict
    // ours; the original is a vtable call (slot 15) at the prologue's end (0x855754)
    if (!reimpl::LtiRenderer_BeginSubmit(render_shell())) {
        atlas_once::end_walk(pass);
        g_InRenderFrame::set(0);
        return;
    }

    // ---- frame start 0x85575a-0x8557ab ----
    uint16_t idx = g_PrimitiveHead::get();
    frame_start();
    // VR: pass 1 renders the offscreen overhead satellite camera feed into its
    // 640x360 HDR target and tonemaps/blits it into kPda (mc2vr_pda) BEFORE
    // gui_layer_targets draws the 2D "Satellite overlay" widgets on top of it.
    if (pass == 1 && satellite_feed::has_records() && satellite_feed::draw(&submit_satellite_record)) {
        end_view_type();
        frame_start();
    }
    // VR: pass 1 draws the widget layers into their targets before the walk:
    // the gun panels drawn in it sample them (vr/gui_layer_targets.hpp). The
    // walk then starts from the stock frame-start state again.
    if (pass == 1 && gui_layer_targets::draw(&enter_layer_view_type, &submit_layer_record)) {
        end_view_type();
        frame_start();
    }

    // ---- the sorted record list 0x855874-0x8563af ----
    const bool hud_layer = hud::active();
    uint32_t hud_records = 0;
    uint32_t ordinal = 0;
    while (idx != kPrimListEnd) {
        PgPrimitive *const rec = g_PrimitiveBase::get() + idx;
        gui_census::on_record(idx, rec);  // debug tap
        if (atlas_once::on_record(ordinal++, idx)) {
            // pass 2: inside pass 1's shadow-atlas span
        } else if (satellite_feed::is_satellite_record(idx)) {
            // VR: offscreen overhead satellite camera record: drawn in pass 1 before the walk
        } else if (gui_layer_targets::is_layer_record(idx)) {
            // VR: a widget layer's (inside the HUD's range): drawn before the walk
        } else if (hud_layer && hud::is_hud_record(idx)) {
            if (pass == 1 && hud_records < kMaxHudRecords) g_hud_records[hud_records++] = idx;
        } else {
            const adaptation::Replay replay = adaptation::on_record(rec->cmdStream, pass);
            if (replay != adaptation::Replay::Skip) submit_record(rec, replay == adaptation::Replay::Normal);
        }
        idx = g_PrimitiveSortKeys::at(idx).next;
    }
    if (hud_records != 0) {
        hud::begin_draw();
        for (uint32_t i = 0; i < hud_records; i++) {
            submit_record(g_PrimitiveBase::get() + g_hud_records[i]);
        }
        hud::end_draw();
    }
    view_rewrite::on_record_shader(nullptr);  // no record after the walk
    atlas_once::end_walk(pass);

    LtiRenderer_EndSubmit(render_shell());
    end_view_type();
    g_InRenderFrame::set(0);
    grab_rings::draw(pass);  // on top of the world, under the UI overlays
    ui_stage::draw(pass);    // after EndSubmit: menus StretchRect main -> front there
    view_fade::draw(pass);   // over everything, the UI overlays too
}

} // namespace

// VR: one frame is two complete passes over the same records, LEFT then
// RIGHT; each pass resets its own draw-state caches, so the second
// re-submits the identical frame for the other eye. The frame is also one
// OpenXR frame (vr/xr_session.hpp): it starts with the runtime's wait and this
// frame's views, and ends with the eye pair copied out and submitted. It
// exists only past the original's prologue: a frame the game skips has none.
void PgPrimitive_SubmitToGPU()
{
    g_InRenderFrame::set(1);
    if (!frame_prologue()) {
        g_InRenderFrame::set(0);
        return;  // no frame: no OpenXR frame either
    }
    adaptation::on_frame_begin();  // exposure restore after a render-size switch
    occlusion_queries::on_submit_begin();  // the per-eye occlusion-query ring
    const xr_session::Frame xr = xr_session::begin_frame();  // xrWaitFrame, xrBeginFrame, views
    const xr_session::ViewState *rendered = eye_replay::begin_left_pass(xr);
    ui_stage::begin_frame();  // refreshes eye poses & STAGE->LOCAL for HUD + overlays
    hud::begin_frame();       // after ui_stage: needs compositor ready()
    gui_layer_targets::begin_frame();  // after the HUD's: checked against its ranges
    satellite_feed::begin_frame();
    world_markers::begin_frame();
    submit_pass(1);
    eye_replay::begin_right_pass(xr.show);  // LEFT captured
    submit_pass(2);
    eye_share::Pair pair;
    const bool have_pair = eye_replay::end_frame(xr.show, &pair);  // RIGHT captured, pair flushed
    xr_session::end_frame(xr, rendered, have_pair ? &pair : nullptr);  // copy + xrEndFrame
}

void submit_report_window()
{
    MC2VR_LOG("submit: stream reruns=%u (a mesh's upload stream run again after another technique's constants)",
              g_stream_reruns.exchange(0));
}

} // namespace mc2vr::reimpl
