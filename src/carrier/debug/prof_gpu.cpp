#include "debug/prof_gpu.hpp"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <string>
#include <unordered_map>
#include <vector>

#include "debug/prof.hpp"
#include "game/render_shell.hpp"
#include "hooks/shader_reimpl.hpp"
#include "log.hpp"
#include "reimpl/render/shadow_surfaces.hpp"
#include "vr/render_outputs.hpp"
#include "vr/view_rewrite.hpp"

namespace mc2vr::prof_gpu {

namespace {

enum Cat : uint8_t { CAT_SCENE, CAT_MAIN, CAT_OCCLUSION, CAT_ATLAS, CAT_SQUARE, CAT_OTHER, CAT_CARRIER, CAT_N };
constexpr int kPasses = 3;  // 0 = between passes, 1 = left, 2 = right
const char *const kGroup[kPasses][CAT_N] = {
    {"between: scene", "between: main", "between: occlusion", "between: shadow atlas", "between: square",
     "between: other", "between: carrier"},
    {"pass 1: scene", "pass 1: main", "pass 1: occlusion", "pass 1: shadow atlas", "pass 1: square", "pass 1: other",
     "pass 1: carrier"},
    {"pass 2: scene", "pass 2: main", "pass 2: occlusion", "pass 2: shadow atlas", "pass 2: square", "pass 2: other",
     "pass 2: carrier"},
};

constexpr int kRing = 6;          // frames in flight before a record is reused
constexpr int kReadAge = 3;       // read a record this many frames after it closed
constexpr int kMaxSeg = 256;      // pass/category and copy/clear segments per frame
constexpr int kMaxSegShaders = 8192;  // with the shader split
constexpr uint32_t kShaderEvery = 8;  // the shader split's sampling

struct Seg {
    uint8_t pass, cat;
    IDirect3DPixelShader9 *ps;
    const char *op;  // a copy/clear segment's label, else nullptr
    uint32_t draws;
};

struct Frame {
    bool used = false;      // issued, results not yet read
    bool shaders = false;   // split by pixel shader (occlusion queries too)
    uint32_t frame_id = 0;  // prof's render frame
    uint64_t closed_at = 0;
    int n = 0;
    std::vector<IDirect3DQuery9 *> ts, occ;  // grown on demand, kept for reuse
    std::vector<Seg> seg;
    IDirect3DQuery9 *disjoint = nullptr;
    IDirect3DQuery9 *freq = nullptr;
};

bool g_shaders = false;
IDirect3DDevice9 *g_device = nullptr;
Frame g_ring[kRing];
int g_cur = -1;
uint64_t g_frames = 0;
uint32_t g_pass = 0;
uint8_t g_cat = CAT_OTHER;
uint8_t g_rt_cat = CAT_OTHER;
uint8_t g_cat_before_carrier = CAT_OTHER;
IDirect3DPixelShader9 *g_ps = nullptr;
const char *g_op = nullptr;  // inside op_begin .. op_end
uint64_t g_unread = 0, g_overflow = 0;  // logged at Reset (a run-long tally)

// Shader names (render thread): ours from the registry, the game's by hash.
// The strings live for the run (the trace keeps pointers).
std::unordered_map<IDirect3DPixelShader9 *, const char *> g_ps_names;
std::deque<std::string> g_name_store;

IDirect3DQuery9 *create_query(D3DQUERYTYPE type)
{
    IDirect3DQuery9 *q = nullptr;
    if (g_device == nullptr || FAILED(g_device->CreateQuery(type, &q))) return nullptr;
    return q;
}

void issue(IDirect3DQuery9 *q, DWORD flags)
{
    if (q) q->Issue(flags);
}

bool get(IDirect3DQuery9 *q, void *out, DWORD size)
{
    return q && q->GetData(out, size, 0) == S_OK;
}

void release(IDirect3DQuery9 *&q)
{
    if (q) q->Release();
    q = nullptr;
}

const char *shader_name(IDirect3DPixelShader9 *ps)
{
    if (ps == nullptr) return "no pixel shader";
    const auto it = g_ps_names.find(ps);
    if (it != g_ps_names.end()) return it->second;
    const char *name = hooks::shader_reimpl::info_of(ps).name;
    if (name == nullptr) {
        uint32_t h = 2166136261u;
        UINT size = 0;
        if (SUCCEEDED(ps->GetFunction(nullptr, &size)) && size > 0 && size < (1u << 20)) {
            std::vector<uint8_t> buf(size);
            if (SUCCEEDED(ps->GetFunction(buf.data(), &size))) {
                for (UINT i = 0; i < size; i++) h = (h ^ buf[i]) * 16777619u;
            }
        }
        char tmp[32];
        std::snprintf(tmp, sizeof tmp, "PS %08x", h);
        g_name_store.emplace_back(tmp);
        name = g_name_store.back().c_str();
    }
    g_ps_names.emplace(ps, name);
    return name;
}

// Query slot i of a frame (created on first use).
bool ensure(Frame &f, int i)
{
    while ((int)f.ts.size() <= i + 1) f.ts.push_back(create_query(D3DQUERYTYPE_TIMESTAMP));
    if (f.shaders) {
        while ((int)f.occ.size() <= i) f.occ.push_back(create_query(D3DQUERYTYPE_OCCLUSION));
    }
    if ((int)f.seg.size() <= i) f.seg.resize(i + 1);
    return f.ts[i] && f.ts[i + 1] && (!f.shaders || f.occ[i]);
}

void open_segment()
{
    if (g_cur < 0) return;
    Frame &f = g_ring[g_cur];
    const int cap = f.shaders ? kMaxSegShaders : kMaxSeg;
    if (f.n >= cap || !ensure(f, f.n)) {
        g_overflow++;
        return;  // the last segment absorbs the rest
    }
    if (f.shaders && f.n > 0) issue(f.occ[f.n - 1], D3DISSUE_END);
    issue(f.ts[f.n], D3DISSUE_END);
    if (f.shaders) issue(f.occ[f.n], D3DISSUE_BEGIN);
    f.seg[f.n] = Seg{(uint8_t)g_pass, g_cat, g_ps, g_op, 0};
    if (f.shaders && g_op == nullptr) shader_name(g_ps);  // named while bound: the object is certainly alive
    f.n++;
}

void read_ready()
{
    for (Frame &f : g_ring) {
        if (!f.used || g_frames - f.closed_at < (uint64_t)kReadAge) continue;
        f.used = false;
        BOOL disjoint = TRUE;
        UINT64 freq = 0;
        std::vector<UINT64> t(f.n + 1);
        std::vector<DWORD> px(f.shaders ? f.n : 0);
        bool ok = get(f.disjoint, &disjoint, sizeof disjoint) && get(f.freq, &freq, sizeof freq) && !disjoint &&
                  freq != 0;
        for (int i = 0; ok && i <= f.n; i++) ok = get(f.ts[i], &t[i], sizeof t[i]);
        for (int i = 0; ok && f.shaders && i < f.n; i++) ok = get(f.occ[i], &px[i], sizeof px[i]);
        if (!ok) {
            g_unread++;
            continue;
        }
        std::vector<prof::GpuSegment> segs(f.n);
        for (int i = 0; i < f.n; i++) {
            const Seg &s = f.seg[i];
            const char *name = s.op != nullptr ? s.op : f.shaders ? shader_name(s.ps) : nullptr;
            segs[i] = prof::GpuSegment{kGroup[s.pass][s.cat], name, s.draws, f.shaders ? (uint32_t)px[i] : 0u,
                                       f.shaders && s.op == nullptr};
        }
        prof::gpu_frame(f.frame_id, t.data(), f.n, segs.data(), freq);
    }
}

void close_frame()
{
    if (g_cur < 0) return;
    Frame &f = g_ring[g_cur];
    if (f.n > 0) {
        if (f.shaders) issue(f.occ[f.n - 1], D3DISSUE_END);
        issue(f.ts[f.n], D3DISSUE_END);  // ensure() made slot n
    }
    issue(f.disjoint, D3DISSUE_END);
    f.closed_at = g_frames;
    f.used = f.n > 0;
    g_cur = -1;
}

void open_frame()
{
    read_ready();
    const int idx = (int)(g_frames % kRing);
    Frame &f = g_ring[idx];
    if (f.used) {  // never read back in time: drop it
        f.used = false;
        g_unread++;
    }
    if (f.disjoint == nullptr) f.disjoint = create_query(D3DQUERYTYPE_TIMESTAMPDISJOINT);
    if (f.freq == nullptr) f.freq = create_query(D3DQUERYTYPE_TIMESTAMPFREQ);
    const bool shaders = g_shaders && g_frames % kShaderEvery == 0;
    g_frames++;
    if (!f.disjoint || !f.freq) return;
    f.n = 0;
    f.shaders = shaders;
    f.frame_id = prof::render_frame();
    issue(f.disjoint, D3DISSUE_BEGIN);
    issue(f.freq, D3DISSUE_END);
    g_cur = idx;
    open_segment();
}

} // namespace

bool set_shaders(const char *value)
{
    if (std::strcmp(value, "on") == 0) g_shaders = true;
    else if (std::strcmp(value, "off") == 0) g_shaders = false;
    else return false;
    MC2VR_LOG("trace: debug_trace_shaders=%s", value);
    return true;
}

bool shaders()
{
    return prof::enabled() && g_shaders;
}

void on_pass(uint32_t pass)
{
    if (!prof::enabled()) return;
    if (g_device == nullptr) g_device = render_outputs::device();
    if (g_device == nullptr) return;
    g_pass = pass < kPasses ? pass : 0;
    if (pass == 1) {
        close_frame();
        open_frame();
        return;
    }
    if (pass == 0) {
        // Pass 2 done: the frame ends here, so the GPU time up to the next
        // frame's first timestamp is a gap on the GPU track (between-pass
        // carrier work, else the GPU waiting for commands), not part of the
        // last segment.
        close_frame();
        return;
    }
    open_segment();
}

void on_set_rt(uint32_t w, uint32_t h, IDirect3DSurface9 *surface)
{
    if (!prof::enabled() || g_cur < 0 || g_cat == CAT_CARRIER) return;
    uint8_t *const shell = game::g_RenderShellPtrB::get();
    IDirect3DSurface9 *const scene =
        shell != nullptr ? *reinterpret_cast<IDirect3DSurface9 **>(shell + game::kRenderShellRT0Surface) : nullptr;
    const uint32_t cascade = reimpl::shadow_cascade_size();
    const uint8_t c = (surface != nullptr && surface == scene) ? CAT_SCENE
                      : view_rewrite::is_main_size(w, h)        ? CAT_MAIN
                      : (w == cascade && h == 4 * cascade)      ? CAT_ATLAS
                      : (w == h)                                ? CAT_SQUARE
                                                                : CAT_OTHER;
    g_rt_cat = c;
    if (c == g_cat) return;
    g_cat = c;
    open_segment();
}

void on_view_type(uint8_t view_type)
{
    if (!prof::enabled() || g_cur < 0 || g_cat == CAT_CARRIER) return;
    const uint8_t c = (view_type == 4) ? CAT_OCCLUSION : g_rt_cat;
    if (c == g_cat) return;
    g_cat = c;
    open_segment();
}

void op_begin(const char *label)
{
    if (!prof::enabled() || g_cur < 0) return;
    g_op = label;
    open_segment();
}

void op_begin_copy(uintptr_t caller)
{
    if (!prof::enabled() || g_cur < 0) return;
    // Labels live for the run (the trace keeps pointers): one per caller.
    static std::unordered_map<uintptr_t, const char *> labels;
    auto it = labels.find(caller);
    if (it == labels.end()) {
        char buf[32];
        std::snprintf(buf, sizeof buf, "copy @ 0x%08x", (unsigned)caller);
        g_name_store.emplace_back(buf);
        it = labels.emplace(caller, g_name_store.back().c_str()).first;
    }
    op_begin(it->second);
}

void op_end()
{
    if (!prof::enabled() || g_cur < 0 || g_op == nullptr) return;
    g_op = nullptr;
    open_segment();
}

void on_set_ps(IDirect3DPixelShader9 *ps)
{
    if (ps == g_ps) return;
    g_ps = ps;
    if (g_cur >= 0 && g_ring[g_cur].shaders) open_segment();
}

void on_draw()
{
    if (g_cur < 0) return;
    Frame &f = g_ring[g_cur];
    if (f.n > 0) f.seg[f.n - 1].draws++;
}

void carrier_begin()
{
    if (!prof::enabled() || g_cur < 0 || g_cat == CAT_CARRIER) return;
    g_cat_before_carrier = g_cat;
    g_cat = CAT_CARRIER;
    open_segment();
}

void carrier_end()
{
    if (!prof::enabled() || g_cur < 0 || g_cat != CAT_CARRIER) return;
    g_cat = g_cat_before_carrier;
    open_segment();
}

void on_reset()
{
    if (!prof::enabled()) return;
    for (Frame &f : g_ring) {
        release(f.disjoint);
        release(f.freq);
        for (IDirect3DQuery9 *&q : f.ts) release(q);
        for (IDirect3DQuery9 *&q : f.occ) release(q);
        f.ts.clear();
        f.occ.clear();
        f.used = false;
        f.n = 0;
    }
    g_cur = -1;
    g_device = nullptr;
    g_ps = nullptr;
    g_ps_names.clear();  // shader objects are recreated after Reset (names stay stored)
    MC2VR_LOG("trace: GPU queries released at Reset (unread frames so far %llu, segment overflows %llu)",
              (unsigned long long)g_unread, (unsigned long long)g_overflow);
}

} // namespace mc2vr::prof_gpu
