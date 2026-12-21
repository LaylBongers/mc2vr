#include "debug/prof_scopes.hpp"

#include <safetyhook.hpp>

#include <windows.h>

#include <atomic>
#include <cstdint>

#include "debug/prof.hpp"
#include "hooks/site.hpp"
#include "log.hpp"
#include "qpc.hpp"
#include "reimpl/terrain/quadtree_walk.hpp"
#include "vr/occlusion_queries.hpp"

#if !defined(__i386__)
#error "the scope stub is i386-only (the game is a 32-bit exe)"
#endif

namespace mc2vr::prof_scopes {

namespace {

struct Site {
    uintptr_t va;
    const char *name;         // the slice
    const char *ms_counter;   // "<name> (ms/frame)"
    const char *calls_counter;
    SafetyHookMid hook;
    std::atomic<int64_t> ticks{0};  // this frame, all calls
    std::atomic<uint32_t> calls{0};
};

// Inside RenderShell_BuildSceneRecords (docs/reverse_engineering/scene_record_build.md,
// docs/occluder_boxes.md).
Site g_sites[] = {
    {0x00466da0, "Scene_EmitViewPrimitives", "Scene_EmitViewPrimitives (ms/frame)",
     "Scene_EmitViewPrimitives (calls/frame)", {}, {}, {}},
    {0x00468ea0, "ViewObjects_DrawAndEmitOcclusionBoxes", "ViewObjects_DrawAndEmitOcclusionBoxes (ms/frame)",
     "ViewObjects_DrawAndEmitOcclusionBoxes (calls/frame)", {}, {}, {}},
    {0x00468c10, "ObjectOcclusionQueries_PollAndMarkVisible", "ObjectOcclusionQueries_PollAndMarkVisible (ms/frame)",
     "ObjectOcclusionQueries_PollAndMarkVisible (calls/frame)", {}, {}, {}},
    // The terrain plane set (Ghidra plate; docs/profiling.md). The walk itself is
    // reimplemented and instruments itself (reimpl/terrain/quadtree_walk.hpp).
    {0x004a05d0, "Terrain_BuildFrustumPlaneSet", "Terrain_BuildFrustumPlaneSet (ms/frame)",
     "Terrain_BuildFrustumPlaneSet (calls/frame)", {}, {}, {}},
};
constexpr int kSites = sizeof(g_sites) / sizeof(g_sites[0]);
constexpr uint32_t kSlicesPerFrame = 8;

// The calling thread's open scopes (nesting, recursion).
struct Open {
    uintptr_t ret;  // the real return address
    int site;
    int64_t t0;
    bool sliced;
};
constexpr int kDepth = 64;
thread_local Open t_open[kDepth];
thread_local int t_depth = 0;

bool g_installed = false;

} // namespace

} // namespace mc2vr::prof_scopes

// The stub the hooked functions return into: keeps every register, the flags
// and XMM0-7, asks mc2vr_prof_scope_exit for the real return address, and
// returns there.
extern "C" uint32_t mc2vr_prof_scope_exit();
extern "C" void mc2vr_prof_scope_stub();
asm(R"(
    .text
    .globl _mc2vr_prof_scope_stub
    .def _mc2vr_prof_scope_stub; .scl 2; .type 32; .endef
    .intel_syntax noprefix
_mc2vr_prof_scope_stub:
    sub esp, 4                      /* the real return address goes here */
    pushad
    pushfd
    sub esp, 128
    movdqu [esp + 0], xmm0
    movdqu [esp + 16], xmm1
    movdqu [esp + 32], xmm2
    movdqu [esp + 48], xmm3
    movdqu [esp + 64], xmm4
    movdqu [esp + 80], xmm5
    movdqu [esp + 96], xmm6
    movdqu [esp + 112], xmm7
    call _mc2vr_prof_scope_exit
    mov [esp + 164], eax            /* 128 + 4 (flags) + 32 (pushad) */
    movdqu xmm0, [esp + 0]
    movdqu xmm1, [esp + 16]
    movdqu xmm2, [esp + 32]
    movdqu xmm3, [esp + 48]
    movdqu xmm4, [esp + 64]
    movdqu xmm5, [esp + 80]
    movdqu xmm6, [esp + 96]
    movdqu xmm7, [esp + 112]
    add esp, 128
    popfd
    popad
    ret
    .att_syntax prefix
)");

extern "C" uint32_t mc2vr_prof_scope_exit()
{
    using namespace mc2vr::prof_scopes;
    if (t_depth <= 0) {
        mc2vr::fatal("trace: a scope stub was reached with no open scope");
    }
    const Open o = t_open[--t_depth];
    const int64_t t1 = mc2vr::qpc::now();
    Site &s = g_sites[o.site];
    s.ticks.fetch_add(t1 - o.t0, std::memory_order_relaxed);
    if (o.sliced) {
        mc2vr::prof::slice(s.name, o.t0, t1);
    }
    return (uint32_t)o.ret;
}

namespace mc2vr::prof_scopes {

namespace {

template <int I>
void entry(safetyhook::Context &ctx)
{
    if (t_depth >= kDepth) return;  // too deep: this call isn't scoped
    Site &s = g_sites[I];
    const uint32_t n = s.calls.fetch_add(1, std::memory_order_relaxed);
    uintptr_t *const ret = reinterpret_cast<uintptr_t *>(ctx.esp);  // the entry instruction: [esp] = return
    t_open[t_depth++] = Open{*ret, I, qpc::now(), n < kSlicesPerFrame};
    *ret = reinterpret_cast<uintptr_t>(&mc2vr_prof_scope_stub);
}

constexpr safetyhook::MidHookFn kEntry[] = {&entry<0>, &entry<1>, &entry<2>, &entry<3>};
static_assert(sizeof(kEntry) / sizeof(kEntry[0]) == kSites);

} // namespace

void install()
{
    if (!prof::enabled() || g_installed) return;
    for (int i = 0; i < kSites; i++) {
        hooks::create_mid(g_sites[i].hook, g_sites[i].va, kEntry[i], g_sites[i].name);
    }
    g_installed = true;
    MC2VR_LOG("trace: %d scene-build scopes installed (slices for the first %u calls per frame, counters for all)",
              kSites, kSlicesPerFrame);
}

void on_frame_begin()
{
    if (!prof::enabled()) return;
    if (g_installed) {
        for (Site &s : g_sites) {
            const int64_t ticks = s.ticks.exchange(0, std::memory_order_relaxed);
            const uint32_t calls = s.calls.exchange(0, std::memory_order_relaxed);
            prof::counter(s.ms_counter, qpc::to_ms(ticks));
            prof::counter(s.calls_counter, (double)calls);
        }
    }
    // The terrain walk's reimplementation (same counter names as its former scope and decoder probe).
    const reimpl::TerrainWalkFrameStats terrain = reimpl::terrain_walk_take_frame_stats();
    prof::counter("Terrain_QuadtreeWalk (ms/frame)", qpc::to_ms(terrain.ticks));
    prof::counter("Terrain_QuadtreeWalk (calls/frame)", (double)terrain.walks);
    prof::counter("terrain node decode (calls/frame)", (double)terrain.decodes);
    occlusion_queries::trace_frame();
    prof::render_frame_begin();
}

} // namespace mc2vr::prof_scopes
