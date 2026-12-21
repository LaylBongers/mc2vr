#include "debug/prof.hpp"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <string>
#include <vector>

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
    kFrame,          // render frame marker (instant + flow source), arg = frame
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

constexpr uint32_t kRingSize = 1u << 16;  // 2.5 MB per thread, ~15 s of the render thread
constexpr uint32_t kRingMask = kRingSize - 1;
constexpr int kMaxRings = 32;

struct Ring {
    std::atomic<uint32_t> head{0};  // events written (single writer: the owning thread)
    DWORD tid = 0;
    std::atomic<const char *> name{nullptr};
    Event ev[kRingSize];
};

std::atomic<Ring *> g_rings[kMaxRings];
std::atomic<int> g_ring_n{0};
thread_local Ring *t_ring = nullptr;
thread_local bool t_ring_failed = false;

int g_seconds = 10;

Ring *ring()
{
    if (t_ring != nullptr || t_ring_failed) return t_ring;
    const int i = g_ring_n.fetch_add(1);
    void *mem = i < kMaxRings ? VirtualAlloc(nullptr, sizeof(Ring), MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE) : nullptr;
    if (mem == nullptr) {
        t_ring_failed = true;
        return nullptr;
    }
    Ring *r = new (mem) Ring();
    r->tid = GetCurrentThreadId();
    g_rings[i].store(r, std::memory_order_release);
    t_ring = r;
    return r;
}

void push(int64_t t, uint8_t kind, const char *name, const char *arg_name = nullptr, uint64_t arg = 0,
          uint32_t frame = 0, const char *arg2_name = nullptr, uint32_t arg2 = 0)
{
    Ring *r = ring();
    if (r == nullptr) return;
    const uint32_t h = r->head.load(std::memory_order_relaxed);
    Event &e = r->ev[h & kRingMask];
    e.t = t;
    e.name = name;
    e.arg_name = arg_name;
    e.arg = arg;
    e.arg2_name = arg2_name;
    e.arg2 = arg2;
    e.frame = frame;
    e.kind = kind;
    r->head.store(h + 1, std::memory_order_release);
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
constexpr uint32_t kDaUint = 3, kDaName = 10;
} // namespace F

constexpr uint64_t kTypeBegin = 1, kTypeEnd = 2, kTypeInstant = 3, kTypeCounter = 4;
constexpr uint64_t kSeqIncrementalCleared = 1;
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
    std::vector<Event> tmp(kRingSize);
    const char *thread_names[kMaxRings] = {};
    DWORD tids[kMaxRings] = {};
    for (int i = 0; i < ring_n; i++) {
        Ring *r = g_rings[i].load(std::memory_order_acquire);
        if (r == nullptr) continue;
        tids[i] = r->tid;
        thread_names[i] = r->name.load(std::memory_order_relaxed);
        const uint32_t h1 = r->head.load(std::memory_order_acquire);
        const uint32_t first = h1 > kRingSize ? h1 - kRingSize : 0;
        for (uint32_t k = first; k < h1; k++) tmp[k - first] = r->ev[k & kRingMask];
        const uint32_t h2 = r->head.load(std::memory_order_acquire);
        const uint32_t valid = h2 > kRingSize ? h2 - kRingSize : 0;
        for (uint32_t k = std::max(first, valid); k < h1; k++) {
            ev.push_back(Taken{tmp[k - first], i, ((uint64_t)i << 32) | k, 0});
        }
    }

    // The GPU offset: the oldest GPU frame in the window whose CPU frame marker
    // is also there; its first GPU timestamp is placed at that marker.
    uint32_t first_marker = 0;  // the oldest render frame marked inside the window
    for (const Taken &t : ev) {
        if (t.e.kind == kFrame && t.e.t >= t_min && (first_marker == 0 || t.e.frame < first_marker)) {
            first_marker = t.e.frame;
        }
    }
    std::vector<int64_t> marker_t;  // frame - first_marker -> its marker's QPC
    for (const Taken &t : ev) {
        if (t.e.kind != kFrame || first_marker == 0 || t.e.frame < first_marker) continue;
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
        case kGpuFrameBegin:
            d++;
            te.u64(F::kTeType, kTypeBegin);
            te.str(F::kTeName, e.name);
            if (e.kind == kGpuFrameBegin) te.fixed64(F::kTeTerminatingFlows, kFlowBase + e.frame);
            break;
        case kEnd:
        case kGpuEnd:
        case kGpuFrameEnd:
            if (d == 0) continue;
            d--;
            te.u64(F::kTeType, kTypeEnd);
            break;
        case kInstant:
        case kFrame:
            te.u64(F::kTeType, kTypeInstant);
            te.str(F::kTeName, e.name);
            if (e.kind == kFrame) te.fixed64(F::kTeFlows, kFlowBase + e.frame);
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
                da.u64(F::kDaUint, e.arg);
                te.msg(F::kTeAnnotations, da);
            }
            if (e.arg2_name != nullptr) {
                Pb da;
                da.str(F::kDaName, e.arg2_name);
                da.u64(F::kDaUint, e.arg2);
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
    std::fclose(f);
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

void counter(const char *name, double value)
{
    if (g_on) push(qpc::now(), kCounter, name, nullptr, dbits(value));
}

void thread_name(const char *name)
{
    if (!g_on) return;
    if (Ring *r = ring()) r->name.store(name, std::memory_order_relaxed);
}

void render_frame_begin()
{
    if (!g_on) return;
    const int64_t now = qpc::now();
    const uint32_t frame = g_frame.load(std::memory_order_relaxed) + 1;
    g_frame.store(frame, std::memory_order_relaxed);
    push(now, kFrame, "frame", "frame", frame, frame);
    if (g_prev_frame_t != 0) {
        const int64_t dt = now - g_prev_frame_t;
        push(now, kCounter, "render frame period (ms)", nullptr, dbits(qpc::to_ms(dt)));
        detect_hitch(now, dt);
    }
    g_prev_frame_t = now;
}

uint32_t render_frame()
{
    return g_frame.load(std::memory_order_relaxed);
}

void gpu_frame(uint32_t frame, const uint64_t *ticks, int n, const GpuSegment *segs, uint64_t freq)
{
    if (!g_on || n <= 0 || freq == 0 || frame == 0) return;
    push((int64_t)ticks_to_ns(ticks[0], freq), kGpuFrameBegin, "GPU frame", "frame", frame, frame);
    // Runs of segments with one group become a group slice (draws summed);
    // named segments are its children (the shader split of sampled frames).
    int i = 0;
    while (i < n) {
        int j = i;
        uint32_t draws = 0;
        while (j < n && segs[j].group == segs[i].group) draws += segs[j++].draws;
        push((int64_t)ticks_to_ns(ticks[i], freq), kGpuBegin, segs[i].group, "draws", draws, frame);
        for (int k = i; k < j; k++) {
            if (segs[k].name == nullptr) continue;
            push((int64_t)ticks_to_ns(ticks[k], freq), kGpuBegin, segs[k].name, "draws", segs[k].draws, frame,
                 segs[k].has_pixels ? "pixels" : nullptr, segs[k].pixels);
            push((int64_t)ticks_to_ns(ticks[k + 1], freq), kGpuEnd, nullptr, nullptr, 0, frame);
        }
        push((int64_t)ticks_to_ns(ticks[j], freq), kGpuEnd, nullptr, nullptr, 0, frame);
        i = j;
    }
    push((int64_t)ticks_to_ns(ticks[n], freq), kGpuFrameEnd, nullptr, nullptr, 0, frame);
    const double span_ms = (double)(ticks[n] - ticks[0]) * 1000.0 / (double)freq;
    push((int64_t)ticks_to_ns(ticks[n], freq), kGpuCounter, "GPU frame span (ms)", nullptr, dbits(span_ms), frame);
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
