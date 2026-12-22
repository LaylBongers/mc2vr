// See occlusion_queries.hpp.

#include "hooks/occlusion_queries.hpp"

#include <windows.h>

#include <cstdint>
#include <cstring>

#include "game/addresses.h"
#include "game/pg_primitive.hpp"
#include "hooks/site.hpp"
#include "log.hpp"
#include "vr/occlusion_queries.hpp"

namespace mc2vr::hooks {

namespace {

SafetyHookMid g_ring_mid, g_release_mid, g_id_mid, g_depth_obj_mid, g_depth_submesh_mid;

// RenderShell_InitDrawRecordTables, right after `mov [g_OcclusionQueryArray],
// edx` (or the branch that skips it while occlusion queries are off).
void ring_pointer_midhook(safetyhook::Context &)
{
    if (game::g_OcclusionQueryArray::get() != nullptr) {
        game::g_OcclusionQueryArray::set(occlusion_queries::ring());
    }
}

// LtiRenderer_ReleaseRenderTargets' entry: the engine releases its queries.
void release_midhook(safetyhook::Context &)
{
    occlusion_queries::on_release_render_targets();
}

// OcclusionBox_EmitPrimRecord's new ring id in EAX: an id still referenced
// becomes 0xffff (no query).
void id_midhook(safetyhook::Context &ctx)
{
    ctx.eax = occlusion_queries::on_id_allocated(ctx.eax);
}

// ViewObjects_DrawAndEmitOcclusionBoxes: EDI = object right before
// obj->vftable[0x1c](scene) (depth pre-pass emit). Skip occluded objects so
// they aren't drawn into vt1/vt2 when PollAndMarkVisible skips vt5/vt6.
void depth_prepass_obj_midhook(safetyhook::Context &ctx)
{
    if (occlusion_queries::should_skip_depth_prepass(reinterpret_cast<const void *>(ctx.edi))) {
        ctx.eip = MC2_DEPTH_PREPASS_OBJ_SKIP;
    }
}

// FUN_00478fd0 (mesh depth pre-pass emitter): EDI = submesh_ptr (stride 0x1c4).
// Frustum-cull the sub-mesh's bounding sphere (+0x160) just like FUN_004787f0.
void depth_prepass_submesh_midhook(safetyhook::Context &ctx)
{
    if (occlusion_queries::should_skip_depth_submesh(reinterpret_cast<const void *>(ctx.edi))) {
        ctx.eip = MC2_DEPTH_PREPASS_SUBMESH_SKIP;
    }
}

// `and eax,0x800003ff` -> `and eax,0x80000fff` (kRingSize - 1). The sign
// fix-up after it (`jns`, then `or eax,0xfffffc00`) is never taken: the
// counter is masked non-negative.
void widen_id_mask()
{
    static_assert(occlusion_queries::kRingSize == 0x1000, "the patched mask is 0xfff");
    uint8_t *const p = reinterpret_cast<uint8_t *>(MC2_RING_ID_MASK_AND);
    static const uint8_t expect[5] = {0x25, 0xff, 0x03, 0x00, 0x80};
    if (std::memcmp(p, expect, sizeof expect) != 0) {
        fatal("occlusion: id mask @ %p is not `and eax,0x800003ff`", (void *)p);
    }
    DWORD old;
    if (!VirtualProtect(p, 5, PAGE_EXECUTE_READWRITE, &old)) {
        fatal("occlusion: id mask @ %p: VirtualProtect failed (%lu)", (void *)p, GetLastError());
    }
    p[2] = 0x0f;
    VirtualProtect(p, 5, old, &old);
    FlushInstructionCache(GetCurrentProcess(), p, 5);
}

} // namespace

void install_occlusion_queries()
{
    create_mid(g_ring_mid, MC2_RING_POINTER_SET, ring_pointer_midhook, "occlusion ring-pointer MidHook");
    create_mid(g_release_mid, MC2_RELEASE_RENDER_TARGETS, release_midhook, "occlusion release MidHook");
    widen_id_mask();
    create_mid(g_id_mid, MC2_RING_ID_READY, id_midhook, "occlusion id-guard MidHook");
    create_mid(g_depth_obj_mid, MC2_DEPTH_PREPASS_OBJ_CALL, depth_prepass_obj_midhook,
               "depth-prepass occluded-object skip MidHook");
    create_mid(g_depth_submesh_mid, MC2_DEPTH_PREPASS_SUBMESH_CHECK, depth_prepass_submesh_midhook,
               "depth-prepass submesh frustum-cull MidHook");
    MC2VR_LOG("occlusion: carrier ring installed (%u slots, per-eye queries) + depth-prepass culling",
              occlusion_queries::kRingSize);
}

} // namespace mc2vr::hooks
