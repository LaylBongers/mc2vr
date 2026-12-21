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

#if !defined(__i386__)
#error "the scope stub is i386-only (the game is a 32-bit exe)"
#endif

namespace mc2vr::prof_scopes {

namespace {

struct Site {
    uintptr_t va;
    const char *name;  // the slice
    SafetyHookMid hook;
    std::atomic<uint32_t> calls{0};  // this frame (the slice cap)
};

// Inside RenderShell_BuildSceneRecords (docs/reverse_engineering/scene_record_build.md):
// the draw-record emitters, one call per frame. (The terrain walk inside it is
// reimplemented and traces itself, reimpl/terrain/quadtree_walk.hpp.)
Site g_sites[] = {
    {0x00466da0, "Scene_EmitViewPrimitives", {}, {}},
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

constexpr safetyhook::MidHookFn kEntry[] = {&entry<0>};
static_assert(sizeof(kEntry) / sizeof(kEntry[0]) == kSites);

} // namespace

void install()
{
    if (!prof::enabled() || g_installed) return;
    for (int i = 0; i < kSites; i++) {
        hooks::create_mid(g_sites[i].hook, g_sites[i].va, kEntry[i], g_sites[i].name);
    }
    g_installed = true;
    MC2VR_LOG("trace: %d scene-build scope(s) installed (slices for the first %u calls per frame)", kSites,
              kSlicesPerFrame);
}

void on_frame_begin()
{
    if (!prof::enabled()) return;
    if (g_installed) {
        for (Site &s : g_sites) s.calls.store(0, std::memory_order_relaxed);
    }
    // The previous frame's terrain leaf decodes (reimpl/terrain/quadtree_walk.hpp).
    prof::counter("terrain leaves decoded (/frame)", (double)reimpl::terrain_walk_take_frame_decodes());
    prof::render_frame_begin();
}

} // namespace mc2vr::prof_scopes
