#include "debug/prof.hpp"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <new>
#include <string>
#include <unordered_map>
#include <vector>

#include "debug/prof_gpu.hpp"
#include "debug/prof_samples.hpp"
#include "log.hpp"
#include "qpc.hpp"

namespace mc2vr::prof {

bool g_on = false;

namespace {

// ---- events and per-thread rings ----------------------------------------------

enum Kind : uint8_t {
    kBegin,
    kEnd,
    kInstant,
    kCounter,
    kAnchor,         // pass-1 start of a render frame: places the GPU track (not written)
    kFrameBegin,     // "Frame N" on the render thread (flow source), frame = N
    kFrameEnd,
    kGpuFrameBegin,  // GPU-clock events: t in GPU nanoseconds
    kGpuFrameEnd,
    kGpuBegin,
    kGpuEnd,
    kGpuCounter,
};

bool is_gpu(uint8_t k) { return k >= kGpuFrameBegin; }

struct Event {
    int64_t t;              // QPC ticks; GPU nanoseconds for the GPU kinds
    const char *name;
    const char *arg_name;   // nullptr: no annotation
    uint64_t arg;           // the annotation, or a counter's double bits
    const char *arg2_name;  // a second annotation (GPU slices: draws next to pixels)
    uint32_t arg2;
    uint32_t frame;
    uint8_t kind;
    uint8_t pad[3];
};
static_assert(sizeof(Event) == 40);

constexpr uint32_t kRingSize = 1u << 16;  // events per thread: 2.5 MB, ~10 s of the render thread
// The GPU track's own ring (written by the render thread at readback): the
// shader split (every 8th frame, thousands of segments) would otherwise crowd
// the render thread's ring.
constexpr uint32_t kGpuRingSize = 1u << 17, kGpuRingSizeShaders = 1u << 19;  // 5 / 21 MB
constexpr int kMaxRings = 32;

struct Ring {
    std::atomic<uint32_t> head{0};  // events written (single writer)
    DWORD tid = 0;                  // 0: the GPU ring
    std::atomic<const char *> name{nullptr};
    uint32_t size = 0;              // a power of two
    Event *ev = nullptr;
};

std::atomic<Ring *> g_rings[kMaxRings];
std::atomic<int> g_ring_n{0};
thread_local Ring *t_ring = nullptr;
thread_local bool t_ring_failed = false;

int g_seconds = 10;

Ring *new_ring(uint32_t size, DWORD tid)
{
    const int i = g_ring_n.fetch_add(1);
    if (i >= kMaxRings) return nullptr;
    void *events = VirtualAlloc(nullptr, (size_t)size * sizeof(Event), MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (events == nullptr) return nullptr;
    Ring *r = new (std::nothrow) Ring();
    if (r == nullptr) return nullptr;
    r->tid = tid;
    r->size = size;
    r->ev = static_cast<Event *>(events);
    g_rings[i].store(r, std::memory_order_release);
    return r;
}

Ring *ring()
{
    if (t_ring != nullptr || t_ring_failed) return t_ring;
    t_ring = new_ring(kRingSize, GetCurrentThreadId());
    t_ring_failed = t_ring == nullptr;
    return t_ring;
}

Ring *g_gpu_ring = nullptr;  // render thread only (prof_gpu's readback)
bool g_gpu_ring_failed = false;

Ring *gpu_ring()
{
    if (g_gpu_ring != nullptr || g_gpu_ring_failed) return g_gpu_ring;
    g_gpu_ring = new_ring(prof_gpu::shaders() ? kGpuRingSizeShaders : kGpuRingSize, 0);
    g_gpu_ring_failed = g_gpu_ring == nullptr;
    return g_gpu_ring;
}

// Event::pad[0] flags: the args are signed (written as DebugAnnotation int_value).
constexpr uint8_t kArgSigned = 1, kArg2Signed = 2;

void push_to(Ring *r, int64_t t, uint8_t kind, const char *name, const char *arg_name = nullptr, uint64_t arg = 0,
             uint32_t frame = 0, const char *arg2_name = nullptr, uint32_t arg2 = 0, uint8_t flags = 0)
{
    if (r == nullptr) return;
    const uint32_t h = r->head.load(std::memory_order_relaxed);
    Event &e = r->ev[h & (r->size - 1)];
    e.t = t;
    e.name = name;
    e.arg_name = arg_name;
    e.arg = arg;
    e.arg2_name = arg2_name;
    e.arg2 = arg2;
    e.frame = frame;
    e.kind = kind;
    e.pad[0] = flags;
    r->head.store(h + 1, std::memory_order_release);
}

void push(int64_t t, uint8_t kind, const char *name, const char *arg_name = nullptr, uint64_t arg = 0,
          uint32_t frame = 0, const char *arg2_name = nullptr, uint32_t arg2 = 0, uint8_t flags = 0)
{
    push_to(ring(), t, kind, name, arg_name, arg, frame, arg2_name, arg2, flags);
}

void push_gpu(int64_t t, uint8_t kind, const char *name, const char *arg_name = nullptr, uint64_t arg = 0,
              uint32_t frame = 0, const char *arg2_name = nullptr, uint32_t arg2 = 0)
{
    push_to(gpu_ring(), t, kind, name, arg_name, arg, frame, arg2_name, arg2);
}

uint64_t dbits(double v)
{
    uint64_t b;
    std::memcpy(&b, &v, 8);
    return b;
}

double bitsd(uint64_t b)
{
    double v;
    std::memcpy(&v, &b, 8);
    return v;
}

// ---- render frames and hitch detection (render thread) -----------------------------

std::atomic<uint32_t> g_frame{0};
bool g_frame_open = false;  // render thread: a "Frame N" slice is open
int64_t g_prev_frame_t = 0;
constexpr int kHistory = 128;
int64_t g_dt_hist[kHistory] = {};
int g_dt_n = 0;
int g_over = 0;  // consecutive frames over the hitch threshold

std::atomic<int64_t> g_hitch_at{0};         // QPC of a detected hitch awaiting its dump; 0 none
std::atomic<int64_t> g_cooldown_until{0};   // no new hitch before this QPC
constexpr double kHitchFactor = 1.5;
constexpr int kHitchFrames = 3;
constexpr double kPostRollS = 3.0;    // dump this long after the hitch, so it's mid-window
constexpr double kCooldownS = 30.0;
constexpr int kMaxDumps = 8;
int g_dumps = 0;

void detect_hitch(int64_t now, int64_t dt)
{
    g_dt_hist[g_dt_n++ % kHistory] = dt;
    if (g_dt_n < kHistory) return;
    int64_t tmp[kHistory];
    std::memcpy(tmp, g_dt_hist, sizeof tmp);
    std::nth_element(tmp, tmp + kHistory / 2, tmp + kHistory);
    const double median = (double)tmp[kHistory / 2];
    g_over = (double)dt > kHitchFactor * median ? g_over + 1 : 0;
    if (g_over == kHitchFrames && now >= g_cooldown_until.load(std::memory_order_relaxed) &&
        g_hitch_at.load(std::memory_order_relaxed) == 0) {
        g_hitch_at.store(now, std::memory_order_relaxed);
    }
}

// ---- protobuf encoding (Perfetto's trace format, protos/perfetto/trace) -----------------

struct Pb {
    std::string s;
    void varint(uint64_t v)
    {
        while (v >= 0x80) {
            s.push_back((char)(v | 0x80));
            v >>= 7;
        }
        s.push_back((char)v);
    }
    void tag(uint32_t field, uint32_t wire) { varint((uint64_t)field << 3 | wire); }
    void u64(uint32_t f, uint64_t v)
    {
        tag(f, 0);
        varint(v);
    }
    void fixed64(uint32_t f, uint64_t v)
    {
        tag(f, 1);
        for (int i = 0; i < 8; i++) s.push_back((char)(v >> (8 * i)));
    }
    void dbl(uint32_t f, double v) { fixed64(f, dbits(v)); }
    void bytes(uint32_t f, const char *p, size_t n)
    {
        tag(f, 2);
        varint(n);
        s.append(p, n);
    }
    void str(uint32_t f, const char *v) { bytes(f, v, std::strlen(v)); }
    void msg(uint32_t f, const Pb &m) { bytes(f, m.s.data(), m.s.size()); }
};

// Field numbers (verified against google/perfetto main, 2026-12-21).
namespace F {
constexpr uint32_t kTracePacket = 1;
// TracePacket
constexpr uint32_t kTimestamp = 8, kSeqId = 10, kTrackEvent = 11, kSeqFlags = 13, kTrackDescriptor = 60;
// TrackDescriptor
constexpr uint32_t kTdUuid = 1, kTdName = 2, kTdProcess = 3, kTdThread = 4, kTdParent = 5, kTdCounter = 8,
                   kTdDescription = 14;
// ProcessDescriptor / ThreadDescriptor
constexpr uint32_t kPdPid = 1, kPdName = 6, kThPid = 1, kThTid = 2, kThName = 5;
// TrackEvent
constexpr uint32_t kTeAnnotations = 4, kTeType = 9, kTeTrack = 11, kTeName = 23, kTeDoubleCounter = 44,
                   kTeFlows = 47, kTeTerminatingFlows = 48;
// DebugAnnotation
constexpr uint32_t kDaUint = 3, kDaInt = 4, kDaName = 10;
// CPU samples: TracePacket, ThreadDescriptor (old-style, as the sampler
// importer wants), InternedData, InternedString, Frame, Callstack,
// StreamingProfilePacket (verified against google/perfetto main, 2026-12-21).
constexpr uint32_t kInternedData = 12, kThreadDescriptorOld = 44, kStreamingProfile = 54;
constexpr uint32_t kTdoPid = 1, kTdoTid = 2, kTdoRefUs = 6;
constexpr uint32_t kIdFunctionNames = 5, kIdFrames = 6, kIdCallstacks = 7;
constexpr uint32_t kIsIid = 1, kIsStr = 2;
constexpr uint32_t kFrIid = 1, kFrFunctionName = 2;
constexpr uint32_t kCsIid = 1, kCsFrames = 2;  // frames root first
constexpr uint32_t kSpCallstack = 1, kSpDeltaUs = 2;
} // namespace F

constexpr uint64_t kTypeBegin = 1, kTypeEnd = 2, kTypeInstant = 3, kTypeCounter = 4;
constexpr uint64_t kSeqIncrementalCleared = 1, kSeqNeedsIncremental = 2;
constexpr uint32_t kSeq = 1;

constexpr uint64_t kUuidProcess = 0x6d63327672000000ull;  // "mc2vr"
constexpr uint64_t kUuidGpu = kUuidProcess + 0x10;
constexpr uint64_t kUuidThread = kUuidProcess + 0x100;   // + ring index
constexpr uint64_t kUuidCounter = kUuidProcess + 0x1000; // + counter index
constexpr uint64_t kFlowBase = 0x6d63320000000000ull;    // + frame

void write_packet(FILE *f, const Pb &packet)
{
    Pb wrapped;
    wrapped.msg(F::kTracePacket, packet);
    std::fwrite(wrapped.s.data(), 1, wrapped.s.size(), f);
}

uint64_t qpc_to_ns(int64_t t)
{
    const int64_t f = qpc::freq();
    return (uint64_t)(t / f) * 1000000000ull + (uint64_t)((t % f) * 1000000000ll / f);
}

uint64_t ticks_to_ns(uint64_t t, uint64_t freq)
{
    return (t / freq) * 1000000000ull + (t % freq) * 1000000000ull / freq;
}

// ---- the dump (poller thread) ------------------------------------------------------

struct Taken {
    Event e;
    int ring;
    uint64_t order;  // ring-local sequence: keeps a thread's order at equal timestamps
    uint64_t ns;
};

// debug_trace_samples: one sequence per sampled thread: its ThreadDescriptor
// (the samples' thread and time base) with every interned function name,
// frame (one per function, so the flame graph aggregates by function) and
// callstack, then StreamingProfilePackets of microsecond deltas.
size_t write_samples(FILE *f, int64_t t_min, DWORD pid)
{
    if (!prof_samples::enabled()) return 0;
    std::vector<prof_samples::Sample> all;
    prof_samples::snapshot(t_min, all);
    std::map<uint32_t, std::vector<const prof_samples::Sample *>> by_tid;
    for (const prof_samples::Sample &s : all) by_tid[s.tid].push_back(&s);
    uint32_t seq = 100;
    std::unordered_map<uint32_t, std::string> names;  // pc -> frame name
    for (auto &[tid, list] : by_tid) {
        std::stable_sort(list.begin(), list.end(),
                         [](const prof_samples::Sample *a, const prof_samples::Sample *b) { return a->t < b->t; });
        std::map<std::string, uint64_t> fn_iid;
        std::map<std::vector<uint64_t>, uint64_t> cs_iid;
        std::vector<uint64_t> sample_cs(list.size());
        Pb interned;
        for (size_t i = 0; i < list.size(); i++) {
            std::vector<uint64_t> frames;  // root first
            const std::vector<uint32_t> &pcs = list[i]->pcs;
            for (size_t k = pcs.size(); k-- > 0;) {
                auto it = names.find(pcs[k]);
                if (it == names.end()) it = names.emplace(pcs[k], prof_samples::frame_name(pcs[k])).first;
                auto [fit, added] = fn_iid.emplace(it->second, fn_iid.size() + 1);
                if (added) {
                    Pb is, fr;
                    is.u64(F::kIsIid, fit->second);
                    is.str(F::kIsStr, fit->first.c_str());
                    interned.msg(F::kIdFunctionNames, is);
                    fr.u64(F::kFrIid, fit->second);  // one frame per function, same iid
                    fr.u64(F::kFrFunctionName, fit->second);
                    interned.msg(F::kIdFrames, fr);
                }
                if (frames.empty() || frames.back() != fit->second) frames.push_back(fit->second);  // fold recursion
            }
            auto [cit, added] = cs_iid.emplace(frames, cs_iid.size() + 1);
            if (added) {
                Pb cs;
                cs.u64(F::kCsIid, cit->second);
                for (uint64_t fr : frames) cs.u64(F::kCsFrames, fr);
                interned.msg(F::kIdCallstacks, cs);
            }
            sample_cs[i] = cit->second;
        }
        const int64_t ref_us = (int64_t)(qpc_to_ns(list.front()->t) / 1000);
        {
            Pb td, p;
            td.u64(F::kTdoPid, pid);
            td.u64(F::kTdoTid, tid);
            td.u64(F::kTdoRefUs, (uint64_t)ref_us);
            p.u64(F::kSeqId, seq);
            p.u64(F::kSeqFlags, kSeqIncrementalCleared);
            p.msg(F::kThreadDescriptorOld, td);
            p.msg(F::kInternedData, interned);
            write_packet(f, p);
        }
        int64_t prev_us = ref_us;
        constexpr size_t kChunk = 256;
        for (size_t i = 0; i < list.size(); i += kChunk) {
            Pb sp, p;
            const size_t end = std::min(list.size(), i + kChunk);
            for (size_t k = i; k < end; k++) sp.u64(F::kSpCallstack, sample_cs[k]);
            for (size_t k = i; k < end; k++) {
                const int64_t us = (int64_t)(qpc_to_ns(list[k]->t) / 1000);
                sp.u64(F::kSpDeltaUs, (uint64_t)(us - prev_us));  // int64 varint (deltas >= 0)
                prev_us = us;
            }
            p.u64(F::kSeqId, seq);
            p.u64(F::kSeqFlags, kSeqNeedsIncremental);
            p.msg(F::kStreamingProfile, sp);
            write_packet(f, p);
        }
        seq++;
    }
    return all.size();
}

std::wstring dump_path(const char *reason)
{
    wchar_t path[MAX_PATH];
    HMODULE self = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            (LPCWSTR)&dump_path, &self) ||
        !GetModuleFileNameW(self, path, MAX_PATH)) {
        return L"";
    }
    wchar_t *slash = wcsrchr(path, L'\\');
    if (slash == nullptr) return L"";
    swprintf(slash + 1, MAX_PATH - (slash + 1 - path), L"mc2vr_trace_%02d_%hs.pftrace", g_dumps, reason);
    return path;
}

void dump(const char *reason)
{
    const int64_t now = qpc::now();
    const int64_t t_min = now - (int64_t)g_seconds * qpc::freq();
    const int ring_n = std::min(g_ring_n.load(), kMaxRings);

    // Snapshot each ring: copy, then keep only entries the writer can't have
    // overwritten while we copied.
    std::vector<Taken> ev;
    std::vector<Event> tmp;
    const char *thread_names[kMaxRings] = {};
    DWORD tids[kMaxRings] = {};
    for (int i = 0; i < ring_n; i++) {
        Ring *r = g_rings[i].load(std::memory_order_acquire);
        if (r == nullptr) continue;
        tids[i] = r->tid;
        thread_names[i] = r->name.load(std::memory_order_relaxed);
        const uint32_t size = r->size;
        tmp.resize(size);
        const uint32_t h1 = r->head.load(std::memory_order_acquire);
        const uint32_t first = h1 > size ? h1 - size : 0;
        for (uint32_t k = first; k < h1; k++) tmp[k - first] = r->ev[k & (size - 1)];
        const uint32_t h2 = r->head.load(std::memory_order_acquire);
        const uint32_t valid = h2 > size ? h2 - size : 0;
        for (uint32_t k = std::max(first, valid); k < h1; k++) {
            ev.push_back(Taken{tmp[k - first], i, ((uint64_t)i << 32) | k, 0});
        }
    }

    // The GPU offset: the oldest GPU frame in the window whose CPU frame marker
    // is also there; its first GPU timestamp is placed at that marker.
    uint32_t first_marker = 0;  // the oldest render frame marked inside the window
    for (const Taken &t : ev) {
        if (t.e.kind == kAnchor && t.e.t >= t_min && (first_marker == 0 || t.e.frame < first_marker)) {
            first_marker = t.e.frame;
        }
    }
    std::vector<int64_t> marker_t;  // frame - first_marker -> its marker's QPC
    for (const Taken &t : ev) {
        if (t.e.kind != kAnchor || first_marker == 0 || t.e.frame < first_marker) continue;
        const size_t k = t.e.frame - first_marker;
        if (k >= marker_t.size()) marker_t.resize(k + 1, 0);
        marker_t[k] = t.e.t;
    }
    uint32_t anchor_frame = 0;
    bool have_anchor = false;
    uint64_t anchor_gpu = 0;
    int64_t anchor_cpu = 0;
    for (const Taken &t : ev) {
        if (t.e.kind != kGpuFrameBegin || first_marker == 0 || t.e.frame < first_marker) continue;
        const size_t k = t.e.frame - first_marker;
        if (k >= marker_t.size() || marker_t[k] == 0) continue;
        if (!have_anchor || t.e.frame < anchor_frame) {
            anchor_frame = t.e.frame;
            anchor_gpu = (uint64_t)t.e.t;
            anchor_cpu = marker_t[k];
            have_anchor = true;
        }
    }
    const uint64_t ns_min = qpc_to_ns(t_min);
    const int64_t gpu_offset = have_anchor ? (int64_t)qpc_to_ns(anchor_cpu) - (int64_t)anchor_gpu : 0;
    std::vector<Taken> kept;
    kept.reserve(ev.size());
    for (Taken &t : ev) {
        if (is_gpu(t.e.kind)) {
            if (!have_anchor || t.e.frame < anchor_frame) continue;
            t.ns = (uint64_t)((int64_t)t.e.t + gpu_offset);
        } else {
            if (t.e.t < t_min) continue;
            t.ns = qpc_to_ns(t.e.t);
        }
        if (t.ns < ns_min) continue;
        kept.push_back(t);
    }
    std::stable_sort(kept.begin(), kept.end(), [](const Taken &a, const Taken &b) {
        return a.ns != b.ns ? a.ns < b.ns : a.order < b.order;
    });

    const std::wstring path = dump_path(reason);
    FILE *f = path.empty() ? nullptr : _wfopen(path.c_str(), L"wb");
    if (f == nullptr) {
        MC2VR_LOG("trace: couldn't open the dump file (%s)", reason);
        return;
    }

    // Descriptors: the process, its threads, the GPU track, the counters.
    const DWORD pid = GetCurrentProcessId();
    {
        Pb pd, td, p;
        pd.u64(F::kPdPid, pid);
        pd.str(F::kPdName, "Mercenaries2 (mc2vr)");
        td.u64(F::kTdUuid, kUuidProcess);
        td.msg(F::kTdProcess, pd);
        p.u64(F::kSeqId, kSeq);
        p.u64(F::kSeqFlags, kSeqIncrementalCleared);
        p.msg(F::kTrackDescriptor, td);
        write_packet(f, p);
    }
    for (int i = 0; i < ring_n; i++) {
        if (tids[i] == 0) continue;
        char name[64];
        if (thread_names[i] != nullptr) {
            std::snprintf(name, sizeof name, "%s", thread_names[i]);
        } else {
            std::snprintf(name, sizeof name, "thread %lu", (unsigned long)tids[i]);
        }
        Pb th, td, p;
        th.u64(F::kThPid, pid);
        th.u64(F::kThTid, tids[i]);
        th.str(F::kThName, name);
        td.u64(F::kTdUuid, kUuidThread + (uint64_t)i);
        td.msg(F::kTdThread, th);
        p.u64(F::kSeqId, kSeq);
        p.msg(F::kTrackDescriptor, td);
        write_packet(f, p);
    }
    {
        Pb td, p;
        td.u64(F::kTdUuid, kUuidGpu);
        td.u64(F::kTdParent, kUuidProcess);
        td.str(F::kTdName, "GPU (own clock, grouped by frame)");
        td.str(F::kTdDescription,
               "D3D9 timestamp segments in the GPU's clock. Durations, gaps and order are exact; the offset to the "
               "CPU tracks is set once per dump (the oldest frame's first GPU timestamp at its pass-1 start), so "
               "horizontal alignment with the CPU means nothing beyond frame membership (follow the flows). "
               "Time the GPU waits for commands inside a segment counts in that segment.");
        p.u64(F::kSeqId, kSeq);
        p.msg(F::kTrackDescriptor, td);
        write_packet(f, p);
    }
    std::vector<const char *> counters;
    auto counter_uuid = [&](const char *name) -> uint64_t {
        for (size_t i = 0; i < counters.size(); i++) {
            if (counters[i] == name || std::strcmp(counters[i], name) == 0) return kUuidCounter + i;
        }
        counters.push_back(name);
        Pb cd, td, p;  // an empty CounterDescriptor: the name carries the unit
        td.u64(F::kTdUuid, kUuidCounter + counters.size() - 1);
        td.u64(F::kTdParent, kUuidProcess);
        td.str(F::kTdName, name);
        td.msg(F::kTdCounter, cd);
        p.u64(F::kSeqId, kSeq);
        p.msg(F::kTrackDescriptor, td);
        write_packet(f, p);
        return kUuidCounter + counters.size() - 1;
    };

    // Events, with slice ends dropped where their begin is outside the window.
    std::vector<int> depth(ring_n + 1, 0);  // [ring_n] = the GPU track
    size_t written = 0;
    for (const Taken &t : kept) {
        const Event &e = t.e;
        const bool gpu = is_gpu(e.kind);
        int &d = depth[gpu ? ring_n : t.ring];
        Pb te;
        uint64_t track = gpu ? kUuidGpu : kUuidThread + (uint64_t)t.ring;
        switch (e.kind) {
        case kBegin:
        case kGpuBegin:
            d++;
            te.u64(F::kTeType, kTypeBegin);
            te.str(F::kTeName, e.name);
            break;
        case kFrameBegin:
        case kGpuFrameBegin: {
            // The frame number in the name ("Frame 1234" / "GPU frame 1234"),
            // so it reads on the track; one flow per frame, CPU -> GPU.
            d++;
            char name[48];
            std::snprintf(name, sizeof name, "%s %u", e.name, e.frame);
            te.u64(F::kTeType, kTypeBegin);
            te.str(F::kTeName, name);
            te.fixed64(e.kind == kFrameBegin ? F::kTeFlows : F::kTeTerminatingFlows, kFlowBase + e.frame);
            break;
        }
        case kEnd:
        case kFrameEnd:
        case kGpuEnd:
        case kGpuFrameEnd:
            if (d == 0) continue;
            d--;
            te.u64(F::kTeType, kTypeEnd);
            break;
        case kInstant:
            te.u64(F::kTeType, kTypeInstant);
            te.str(F::kTeName, e.name);
            break;
        case kCounter:
        case kGpuCounter:
            track = counter_uuid(e.name);
            te.u64(F::kTeType, kTypeCounter);
            te.dbl(F::kTeDoubleCounter, bitsd(e.arg));
            break;
        default:
            continue;
        }
        te.u64(F::kTeTrack, track);
        if (e.kind != kCounter && e.kind != kGpuCounter) {
            if (e.arg_name != nullptr) {
                Pb da;
                da.str(F::kDaName, e.arg_name);
                if (e.pad[0] & kArgSigned) {
                    da.u64(F::kDaInt, (uint64_t)(int64_t)e.arg);
                } else {
                    da.u64(F::kDaUint, e.arg);
                }
                te.msg(F::kTeAnnotations, da);
            }
            if (e.arg2_name != nullptr) {
                Pb da;
                da.str(F::kDaName, e.arg2_name);
                if (e.pad[0] & kArg2Signed) {
                    da.u64(F::kDaInt, (uint64_t)(int64_t)(int32_t)e.arg2);
                } else {
                    da.u64(F::kDaUint, e.arg2);
                }
                te.msg(F::kTeAnnotations, da);
            }
        }
        Pb p;
        p.u64(F::kTimestamp, t.ns);
        p.u64(F::kSeqId, kSeq);
        p.msg(F::kTrackEvent, te);
        write_packet(f, p);
        written++;
    }
    const size_t samples = write_samples(f, t_min, pid);
    std::fclose(f);
    if (prof_samples::enabled()) MC2VR_LOG("trace: %zu CPU samples in the dump", samples);
    MC2VR_LOG("trace: wrote %ls (%s): %zu events over %d s, %d threads, GPU %s", path.c_str(), reason, written,
              g_seconds, ring_n, have_anchor ? "anchored" : "absent");
}

bool g_key_down = false;

} // namespace

bool set_enabled(const char *value)
{
    if (std::strcmp(value, "on") == 0) g_on = true;
    else if (std::strcmp(value, "off") == 0) g_on = false;
    else return false;
    MC2VR_LOG("trace: debug_trace=%s", value);
    return true;
}

bool set_seconds(const char *value)
{
    const int s = std::atoi(value);
    if (s < 1 || s > 60) return false;
    g_seconds = s;
    return true;
}

void begin(const char *name)
{
    if (g_on) push(qpc::now(), kBegin, name);
}

void begin(const char *name, const char *arg_name, uint64_t arg)
{
    if (g_on) push(qpc::now(), kBegin, name, arg_name, arg);
}

void end()
{
    if (g_on) push(qpc::now(), kEnd, nullptr);
}

void slice(const char *name, int64_t t0, int64_t t1, const char *arg_name, uint64_t arg)
{
    if (!g_on) return;
    push(t0, kBegin, name, arg_name, arg);
    push(t1, kEnd, nullptr);
}

void instant(const char *name)
{
    if (g_on) push(qpc::now(), kInstant, name);
}

void slice(const char *name, int64_t t0, int64_t t1, const char *arg_name, uint64_t arg, const char *arg2_name,
           uint32_t arg2)
{
    if (!g_on) return;
    push(t0, kBegin, name, arg_name, arg, 0, arg2_name, arg2);
    push(t1, kEnd, nullptr);
}

void instant(const char *name, const char *arg_name, int32_t arg, const char *arg2_name, int32_t arg2)
{
    if (g_on) push(qpc::now(), kInstant, name, arg_name, (uint64_t)(int64_t)arg, 0, arg2_name, (uint32_t)arg2,
                   kArgSigned | kArg2Signed);
}

void counter(const char *name, double value)
{
    if (g_on) push(qpc::now(), kCounter, name, nullptr, dbits(value));
}

void thread_name(const char *name)
{
    if (!g_on) return;
    if (Ring *r = ring()) r->name.store(name, std::memory_order_relaxed);
    prof_samples::add_current_thread();  // debug_trace_samples: sample the named threads
}

void render_frame_begin()
{
    if (!g_on) return;
    const int64_t now = qpc::now();
    if (g_frame_open) push(now, kFrameEnd, nullptr);  // a frame without stereo passes
    const uint32_t frame = g_frame.load(std::memory_order_relaxed) + 1;
    g_frame.store(frame, std::memory_order_relaxed);
    push(now, kFrameBegin, "Frame", nullptr, 0, frame);
    g_frame_open = true;
    if (g_prev_frame_t != 0) {
        const int64_t dt = now - g_prev_frame_t;
        push(now, kCounter, "render frame period (ms)", nullptr, dbits(qpc::to_ms(dt)));
        detect_hitch(now, dt);
    }
    g_prev_frame_t = now;
}

void render_frame_end()
{
    if (!g_on || !g_frame_open) return;
    push(qpc::now(), kFrameEnd, nullptr);
    g_frame_open = false;
}

void gpu_anchor()
{
    if (g_on) push(qpc::now(), kAnchor, nullptr, nullptr, 0, g_frame.load(std::memory_order_relaxed));
}

uint32_t render_frame()
{
    return g_frame.load(std::memory_order_relaxed);
}

void gpu_frame(uint32_t frame, const uint64_t *ticks, int n, const GpuSegment *segs, uint64_t freq)
{
    if (!g_on || n <= 0 || freq == 0 || frame == 0) return;
    push_gpu((int64_t)ticks_to_ns(ticks[0], freq), kGpuFrameBegin, "GPU frame", "frame", frame, frame);
    // Runs of segments with one group become a group slice (draws summed);
    // named segments are its children (the shader split of sampled frames).
    int i = 0;
    while (i < n) {
        int j = i;
        uint32_t draws = 0;
        while (j < n && segs[j].group == segs[i].group) draws += segs[j++].draws;
        push_gpu((int64_t)ticks_to_ns(ticks[i], freq), kGpuBegin, segs[i].group, "draws", draws, frame);
        for (int k = i; k < j; k++) {
            if (segs[k].name == nullptr) continue;
            push_gpu((int64_t)ticks_to_ns(ticks[k], freq), kGpuBegin, segs[k].name, "draws", segs[k].draws, frame,
                 segs[k].has_pixels ? "pixels" : nullptr, segs[k].pixels);
            push_gpu((int64_t)ticks_to_ns(ticks[k + 1], freq), kGpuEnd, nullptr, nullptr, 0, frame);
        }
        push_gpu((int64_t)ticks_to_ns(ticks[j], freq), kGpuEnd, nullptr, nullptr, 0, frame);
        i = j;
    }
    push_gpu((int64_t)ticks_to_ns(ticks[n], freq), kGpuFrameEnd, nullptr, nullptr, 0, frame);
}

void poll()
{
    if (!g_on) return;
    const bool key = (GetAsyncKeyState(VK_CONTROL) & 0x8000) && (GetAsyncKeyState(VK_F11) & 0x8000);
    const bool pressed = key && !g_key_down;
    g_key_down = key;
    if (g_dumps >= kMaxDumps) return;
    const int64_t now = qpc::now();
    if (pressed) {
        g_dumps++;
        dump("key");
        return;
    }
    const int64_t hitch = g_hitch_at.load(std::memory_order_relaxed);
    if (hitch != 0 && (double)(now - hitch) >= kPostRollS * (double)qpc::freq()) {
        g_dumps++;
        g_cooldown_until.store(now + (int64_t)(kCooldownS * (double)qpc::freq()), std::memory_order_relaxed);
        g_hitch_at.store(0, std::memory_order_relaxed);
        dump("hitch");
    }
}

} // namespace mc2vr::prof
