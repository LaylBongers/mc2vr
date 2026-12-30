// MeshBatch_EmitDepthPrepass — see mesh_batch.hpp. Follows the original
// (0x00478fd0-0x0047932f) block by block. The fix is marked "Fix:".

#include "reimpl/render/mesh_batch.hpp"

#include <atomic>
#include <cstdint>

#include "debug/build_census.hpp"
#include "game/bloom.hpp"   // the scratch constant buffer
#include "game/clouds.hpp"  // RenderShell_Slot17
#include "game/pg_primitive.hpp"
#include "game/render_shell.hpp"
#include "game/scene_objects.hpp"
#include "game/view_context.hpp"
#include "reimpl/render/scratch_stream.hpp"

namespace mc2vr::reimpl {

namespace {

using namespace game;

constexpr uint32_t kTriangleStrip = 5;  // Submit's primType (D3DPT_TRIANGLESTRIP)
constexpr int32_t kMaxSkyConsts = 4;
// The return address of the original's Submit call: what the build census
// files these records under.
constexpr uint32_t kRetSubmit = 0x004792dcu;

std::atomic<uint32_t> g_drawn{0}, g_culled{0};

// Fix: MeshBatch_EmitScene's cull (0x00478810-0x00478855).
bool in_view(const MeshSubmesh &sm)
{
    RenderShell *const shell = render_shell_b();
    const uint8_t *const instance = reinterpret_cast<const uint8_t *>(
        g_PerViewInstanceMatrices +
        (g_PrimBufferIndex::get() * kInstanceMatricesPerBuffer + g_ScratchInstanceMatrixIdx::get()) * 0x40u);
    return Frustum_TestSphere(instance, sm.boundingSphere, &shell->views[shell->curView].ctx.frustum) != 0;
}

// The morph streams (0x0047901c-0x00479180): op 5 per morph target with a
// positive weight (at most 6), the rest of the 6 slots cleared, and the
// weights (x of each vec4) to the technique's morphWeights.
void emit_morph_stream(PgPrimitive &sc, const MeshSubmesh &sm, const MeshInstance &inst)
{
    ScratchStream s;
    const uint32_t off = g_ScratchConstNext::get();
    g_ScratchConstNext::set(off + kMaxMorphStreams * 0x10);
    float *const weights = reinterpret_cast<float *>(g_ScratchConstBase::get() + off);
    int32_t n = 0;
    for (int32_t i = 0; i < sm.morphCount; i++) {
        const float w = inst.morphWeights[sm.morphWeightIdx[i]];
        if (w > 0.0f && n < (int32_t)kMaxMorphStreams) {
            weights[n * 4] = w;
            n++;
            s.op(5);
            s.op((uint32_t)n);
            s.ptr(sm.morphStreams + i * kMorphStreamStride);
        }
    }
    for (; n < (int32_t)kMaxMorphStreams;) {
        weights[n * 4] = 0.0f;
        n++;
        s.op(5);
        s.op((uint32_t)n);
        s.op(0);
    }
    s.upload(2, sm.technique->morphWeights, weights, (int32_t)kMaxMorphStreams);
    sc.cmdStream = s.end();
}

} // namespace

void MeshBatch_EmitDepthPrepass(MeshBatch *batch, MeshInstance *inst)
{
    PgPrimitive &sc = *g_ScratchPrimitive::ptr();
    for (int32_t k = 0; k < batch->submeshCount; k++) {
        MeshSubmesh &sm = batch->submeshes[k];
        if ((inst->materials[*sm.material]->flagsA0 & kMaterialSkipDepthPrepass) != 0) {
            continue;
        }
        // Fix: the frustum cull MeshBatch_EmitScene does.
        if (!in_view(sm)) {
            g_culled.fetch_add(1, std::memory_order_relaxed);
            continue;
        }
        g_drawn.fetch_add(1, std::memory_order_relaxed);

        if (sm.morphCount != 0) {
            emit_morph_stream(sc, sm, *inst);
        }
        // 0x00479185-0x004791f1: a stream of its own replaces the morph
        // stream as the record's (as in the original).
        Technique *const tech = sm.technique;
        if ((int32_t)tech->skyConsts.start_reg >= 0) {
            const uint8_t *const sky = g_GlobalCamCtx::get()->sky->r178;
            ScratchStream s;
            s.upload(2, tech->skyConsts, sky + 0x20, kMaxSkyConsts);
            sc.cmdStream = s.end();
        }

        // 0x004791f6-0x0047924a: the mesh into the scratch record.
        void *streams = sm.streamData;
        sc.streamDataList = streams;
        sc.geometryObj = reinterpret_cast<PgGeometry *>(sm.geometry);
        sc.techniqueIdx = tech->tableIdx;
        sc.streamCount = 1;
        RenderShell_Slot17(g_RenderShellPtr::get(), tech, &streams, 1);
        sc.vertexShader = tech->vertexShader;

        // 0x00479260-0x004792f3: one Submit per draw range.
        for (int32_t r = 0; r < sm.rangeCount; r++) {
            const MeshDrawRange &rg = sm.ranges[r];
            PgMaterial *const mat = inst->materials[rg.material];
            if ((mat->flagsA0 & kMaterialSkipDepthPrepass) != 0) {
                continue;
            }
            PgMaterial_BindScratchAndViewType(mat);
            const uint16_t flags = mat->flagsA0;
            sc.viewType = (flags & kMaterialViewType10) != 0 ? 10 : ((flags & kMaterialAlphaTest) != 0 ? 2 : 1);
            build_census::set_emitter_override(kRetSubmit);
            PgPrimitiveScratchRecord_Submit(rg.primCount, rg.minIndex, kTriangleStrip, rg.maxIndex, rg.startIndex,
                                            rg.vertexCount, 0, sc.materialIdx);
            build_census::set_emitter_override(0);
        }
        sc.cmdStream = nullptr;
    }
}

MeshBatchDepthCounts mesh_batch_depth_counts_take()
{
    return {g_drawn.exchange(0), g_culled.exchange(0)};
}

} // namespace mc2vr::reimpl
