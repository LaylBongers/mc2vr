// The shadow atlas once per frame — see atlas_once.hpp.

#include "vr/atlas_once.hpp"

#include <cstring>

#include "game/dx9.hpp"
#include "game/pg_primitive.hpp"
#include "game/render_cmd.hpp"
#include "game/render_shell.hpp"
#include "log.hpp"
#include "reimpl/render/submit_to_gpu.hpp"

namespace mc2vr::atlas_once {

namespace {

using game::RenderCmdOp;

// Why pass 1's span was not clean (bit mask, per frame).
enum Reason : uint32_t {
    kMulti = 1,      // a second BeginSurfacePass after the span closed
    kUnsafeOp = 2,   // a non-state command in the span (or before op 17 in the end record)
    kOffTarget = 4,  // a draw in the span not into the atlas
    kForeign = 8,    // an atlas surface bound outside the span (pass 1, or between the passes)
    kOpen = 16,      // a span without its end (or an end without a begin, or an empty span)
    kOcclusion = 32, // an occlusion-box draw (view type 4) in the span
};

enum class Phase : uint8_t { Before, In, After };

constexpr uint32_t kRenderStates = 210;  // D3DRS_BLENDOPALPHA + 1
constexpr uint32_t kSamplers = 261;
constexpr uint32_t kSamplerTypes = 16;  // cache stride; types 1..13 are real

// Pass 1's view of this frame's atlas span.
struct Span {
    Phase phase = Phase::Before;
    uint32_t reasons = 0;
    uint32_t start = 0, end = 0;  // walk ordinals: first op-16 record, end (acting op-17) record
    uint16_t start_idx = 0, end_idx = 0;
    uint32_t draws = 0, cascades = 0;
    uint32_t end_draws = 0;        // the end record's own draw (after its op 17: not the atlas)
    uint8_t vt_before_end = 0;     // g_CurViewType when the end record began
    uint32_t cull_before_end = 0;  // g_PassCullMode then
};
Span g_span;

// The caches at pass 1's acting op 17.
uint32_t g_rs[kRenderStates];
uint32_t g_samp[kSamplers * kSamplerTypes];
IDirect3DBaseTexture9 *g_tex[16];
IDirect3DBaseTexture9 *g_vtex[4];

// The walk.
uint32_t g_walk = 0;  // 0 outside a record walk, else the pass
uint32_t g_cur_ordinal = 0;
uint16_t g_cur_idx = 0;
uint32_t g_rec_unsafe = 0;  // opcodes of non-state commands this record ran (pass 1, before its span)
uint8_t g_cur_vt = 0;
uint32_t g_cur_cull = 0;
// Pass 2.
bool g_skipping = false;   // pass 1's span is to be skipped this pass
bool g_in_skip = false;    // inside it
bool g_expect_end = false; // the end record is running: its op 17 must execute

// The device's current targets (the game's surfaces).
IDirect3DSurface9 *g_rt0 = nullptr;
IDirect3DSurface9 *g_ds = nullptr;

// Window counters.
uint32_t w_frames = 0, w_skipped = 0, w_records = 0, w_draws = 0, w_cascades = 0, w_end_draws = 0;
uint32_t w_no_atlas = 0, w_unclean = 0, w_reasons = 0, w_unsafe_ops = 0;
uint32_t w_p2_binds = 0, w_p2_begins = 0, w_mismatch = 0, w_end_missed = 0;
uint32_t w_rs = 0, w_samp = 0, w_tex = 0;
uint32_t g_unclean_logs = 0;

bool is_state_op(uint32_t op)
{
    switch (static_cast<RenderCmdOp>(op)) {
    case RenderCmdOp::End:
    case RenderCmdOp::SetRenderState:
    case RenderCmdOp::SetVSConstants:
    case RenderCmdOp::SetPSConstants:
    case RenderCmdOp::BindVertexTexture:
    case RenderCmdOp::SetStreamSource:
    case RenderCmdOp::SetCullMode:
    case RenderCmdOp::BeginSurfacePass:
    case RenderCmdOp::EndSurfacePass:
    case RenderCmdOp::BindTextureAndSamplers:
    case RenderCmdOp::Nop:
    case RenderCmdOp::BindViewTexture:
    case RenderCmdOp::UnbindTextureStage:
        return true;
    default:
        return false;
    }
}

void unclean(uint32_t reason, uint32_t detail = 0)
{
    if ((g_span.reasons & reason) == 0 && g_unclean_logs < 8) {
        g_unclean_logs++;
        MC2VR_LOG("shadow: atlas once: pass 1's span not clean (reason 0x%x, detail %u) at walk ordinal %u record %u "
                  "(pass %u) — pass 2 replays the atlas this frame",
                  (unsigned)reason, (unsigned)detail, (unsigned)g_cur_ordinal, (unsigned)g_cur_idx, (unsigned)g_walk);
    }
    g_span.reasons |= reason;
}

bool in_span_pass1()
{
    return g_walk == 1 && g_span.phase == Phase::In;
}

void snapshot()
{
    std::memcpy(g_rs, game::g_RenderStateCache::data(), sizeof(g_rs));
    std::memcpy(g_samp, game::g_SamplerStateCache::data(), sizeof(g_samp));
    std::memcpy(g_tex, game::g_StageTextureCache::data(), sizeof(g_tex));
    std::memcpy(g_vtex, game::g_VertexStageTextureCache::data(), sizeof(g_vtex));
}

// Pass 2, at the end record of the skipped span: the state pass 1 had there.
void restore()
{
    // The view-type transition pass 1 made into the span (its teardown of the
    // previous type), so the end record's own transition is pass 1's.
    reimpl::RenderShell_SetViewType(g_span.vt_before_end);

    uint32_t *const rs = game::g_RenderStateCache::data();
    for (uint32_t s = 0; s < kRenderStates; s++) {
        if (rs[s] != g_rs[s]) {
            game::Dx9_SetRenderState(static_cast<D3DRENDERSTATETYPE>(s), g_rs[s]);
            w_rs++;
        }
    }
    uint32_t *const samp = game::g_SamplerStateCache::data();
    for (uint32_t s = 0; s < kSamplers; s++) {
        for (uint32_t t = D3DSAMP_ADDRESSU; t <= D3DSAMP_DMAPOFFSET; t++) {
            const uint32_t i = s * kSamplerTypes + t;
            if (samp[i] != g_samp[i]) {
                game::Dx9_SetSamplerState(s, static_cast<D3DSAMPLERSTATETYPE>(t), g_samp[i]);
                w_samp++;
            }
        }
    }
    for (uint32_t i = 0; i < 16; i++) {
        if (game::g_StageTextureCache::at(i) != g_tex[i]) {
            game::Dx9_SetTexture(i, 0, g_tex[i]);
            w_tex++;
        }
    }
    for (uint32_t i = 0; i < 4; i++) {
        if (game::g_VertexStageTextureCache::at(i) != g_vtex[i]) {
            game::Dx9_SetTexture(D3DVERTEXTEXTURESAMPLER0 + i, 0, g_vtex[i]);
            w_tex++;
        }
    }
    game::g_PassCullMode::set(g_span.cull_before_end);
    game::Dx9_SetRenderTarget(1, nullptr);  // BeginSurfacePass leaves RT1 unbound

    // The draw-state cache as at pass start: the end record re-uploads and
    // re-binds everything. The view type stays (it is the device's), and the
    // stencil block re-applies (0xff is no mode).
    const uint8_t vt = game::g_CurViewType::get();
    game::RenderShell_ResetDrawStateCache(reinterpret_cast<void *>(game::kDrawStateCacheBlock));
    game::g_CurViewType::set(vt);
    game::g_CurStencilMode::set(0xff);
}

void foreign_bind()
{
    if (g_walk == 2) {
        w_p2_binds++;
    } else {
        unclean(kForeign);
    }
}

} // namespace

void begin_walk(uint32_t pass)
{
    g_walk = pass;
    g_in_skip = g_expect_end = false;
    if (pass == 1) {
        g_span = Span{};
        g_skipping = false;
        return;
    }
    if (pass != 2) return;
    w_frames++;
    if (g_span.phase == Phase::Before) {
        w_no_atlas++;
    } else if (g_span.reasons != 0) {
        w_unclean++;
        w_reasons |= g_span.reasons;
    } else {
        g_skipping = true;
    }
}

void end_walk(uint32_t pass)
{
    if (pass == 1 && g_span.phase == Phase::In) {
        unclean(kOpen);
    }
    if (pass == 2) {
        if (g_expect_end) w_end_missed++;
        g_skipping = g_in_skip = g_expect_end = false;
    }
    g_walk = 0;
}

bool on_record(uint32_t ordinal, uint16_t idx)
{
    g_cur_ordinal = ordinal;
    g_cur_idx = idx;
    g_rec_unsafe = 0;
    if (g_walk == 1) {
        g_cur_vt = game::g_CurViewType::get();
        g_cur_cull = game::g_PassCullMode::get();
        return false;
    }
    if (g_walk != 2 || !g_skipping) return false;
    if (!g_in_skip) {
        if (ordinal != g_span.start) return false;
        if (idx != g_span.start_idx) {  // not the same walk (not expected): replay
            w_mismatch++;
            g_skipping = false;
            return false;
        }
        g_in_skip = true;
    }
    if (ordinal < g_span.end) {
        w_records++;
        return true;
    }
    // The end record: runs, on pass 1's state.
    if (idx != g_span.end_idx) w_mismatch++;
    g_in_skip = g_skipping = false;
    restore();
    g_expect_end = true;
    w_skipped++;
    w_draws += g_span.draws;
    w_cascades += g_span.cascades;
    w_end_draws += g_span.end_draws;
    return false;
}

void on_stream_op(uint32_t op)
{
    if (g_walk != 1 || is_state_op(op)) return;
    if (g_span.phase == Phase::In) {
        w_unsafe_ops |= 1u << op;
        unclean(kUnsafeOp, op);
    } else if (g_span.phase == Phase::Before) {
        g_rec_unsafe |= 1u << op;  // matters if this record turns out to start the span
    }
}

void on_surface_begin(uint32_t a3)
{
    if ((int32_t)(a3 - 1) < 0) return;  // the callee's own gate: no effect
    if (g_walk == 2) {
        w_p2_begins++;
        return;
    }
    if (g_walk != 1) return;
    if (g_span.phase == Phase::Before) {
        g_span.phase = Phase::In;
        g_span.start = g_cur_ordinal;
        g_span.start_idx = g_cur_idx;
        if (g_rec_unsafe != 0) {
            w_unsafe_ops |= g_rec_unsafe;
            unclean(kUnsafeOp);
        }
    } else if (g_span.phase == Phase::After) {
        unclean(kMulti);
    }
    g_span.cascades++;
}

void on_surface_end(uint32_t a1, uint32_t a2, uint32_t a3)
{
    // RenderCmd_EndSurfacePass acts only for cascade 3 (its Ghidra plate).
    if ((int32_t)(a3 - 1) < 0 || a1 != 0 || a2 != 3) return;
    if (g_walk == 2) {
        g_expect_end = false;  // the end record's op 17 ran
        return;
    }
    if (g_walk != 1) return;
    if (g_span.phase != Phase::In) {
        unclean(kOpen);
        return;
    }
    g_span.phase = Phase::After;
    g_span.end = g_cur_ordinal;
    g_span.end_idx = g_cur_idx;
    g_span.vt_before_end = g_cur_vt;
    g_span.cull_before_end = g_cur_cull;
    if (g_span.end == g_span.start) unclean(kOpen);  // nothing to skip
    snapshot();
}

void on_draw(uint8_t view_type)
{
    if (g_walk == 1 && g_span.phase == Phase::After && g_cur_ordinal == g_span.end) g_span.end_draws++;
    if (!in_span_pass1()) return;
    g_span.draws++;
    const game::RenderShell *const shell = game::render_shell();
    if (g_rt0 != shell->shadowColorSurface || g_ds != shell->shadowSurface) unclean(kOffTarget);
    if (view_type == 4) unclean(kOcclusion);
}

void on_set_rt(uint32_t index, IDirect3DSurface9 *surface)
{
    if (index == 0) g_rt0 = surface;
    if (surface != nullptr && surface == game::render_shell()->shadowColorSurface && !in_span_pass1()) foreign_bind();
}

void on_set_depth(IDirect3DSurface9 *surface)
{
    g_ds = surface;
    if (surface != nullptr && surface == game::render_shell()->shadowSurface && !in_span_pass1()) foreign_bind();
}

void report_window()
{
    if (w_frames != 0) {
        // Working (gameplay): skipped = frames, records/draws per frame = pass
        // 1's atlas span, cascades 4; atlasBinds = begins = mismatch =
        // endMissed = 0. Menus/loading: noAtlas.
        const double n = w_skipped != 0 ? (double)w_skipped : 1.0;
        MC2VR_LOG("shadow: atlas once: frames=%u skipped=%u (per frame: records %.0f, draws %.0f, cascades %.1f; end record draws %u) | "
                  "replayed: noAtlas=%u unclean=%u reasons=0x%x unsafeOps=0x%x | pass 2: atlasBinds=%u begins=%u "
                  "mismatch=%u endMissed=%u | restored rs=%u samp=%u tex=%u",
                  w_frames, w_skipped, w_records / n, w_draws / n, w_cascades / n, w_end_draws, w_no_atlas, w_unclean,
                  (unsigned)w_reasons, (unsigned)w_unsafe_ops, w_p2_binds, w_p2_begins, w_mismatch, w_end_missed,
                  w_rs, w_samp, w_tex);
    }
    w_frames = w_skipped = w_records = w_draws = w_cascades = w_end_draws = 0;
    w_no_atlas = w_unclean = w_reasons = w_unsafe_ops = 0;
    w_p2_binds = w_p2_begins = w_mismatch = w_end_missed = 0;
    w_rs = w_samp = w_tex = 0;
}

} // namespace mc2vr::atlas_once
