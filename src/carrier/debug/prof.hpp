// debug_trace=on: a per-frame CPU/GPU timeline, written as Perfetto traces
// (docs/profiling.md). Open the .pftrace files at ui.perfetto.dev (the trace
// stays in the browser).
//   - Flight recorder: every instrumented thread writes compact events into its
//     own lock-free ring; nothing is formatted or logged on game threads.
//   - A dump writes the last debug_trace_seconds (default 10) as
//     mc2vr_trace_<n>_<reason>.pftrace next to the carrier, on the poller
//     thread: automatically a few seconds after a hitch (render frames over
//     1.5x the recent display period for 3 frames in a row; 30 s cooldown, at
//     most 8 per run), or on Ctrl+F11.
//   - CPU: QPC timestamps (Wine: CLOCK_BOOTTIME in 100 ns, Perfetto's default
//     clock, so a Linux system trace can be merged).
//   - GPU: D3D9 timestamp segments (prof_gpu), in the GPU's own clock,
//     grouped by render frame (a flow from each "Frame N"). Their offset
//     to the CPU tracks is set once per dump from the oldest frame (its first
//     GPU timestamp at its pass-1 start): durations, gaps and order within the
//     GPU track are exact; the horizontal alignment with the CPU tracks means
//     nothing beyond frame membership.
// Inert (one predictable branch per call site) unless enabled.
#pragma once

#include <cstdint>

namespace mc2vr::prof {

bool set_enabled(const char *value);         // debug_trace=on|off
bool set_seconds(const char *value);         // debug_trace_seconds=N (1..60)
extern bool g_on;                            // set once from the conf, before any thread uses it
inline bool enabled() { return g_on; }

// Names and arg names must be string literals (or otherwise live forever):
// events store the pointer.
void begin(const char *name);
void begin(const char *name, const char *arg_name, uint64_t arg);
void end();
// A slice already over, with explicit QPC ticks (e.g. coalesced Sleep(0) runs).
void slice(const char *name, int64_t t0, int64_t t1, const char *arg_name = nullptr, uint64_t arg = 0);
// The same with two args (e.g. a count and an id).
void slice(const char *name, int64_t t0, int64_t t1, const char *arg_name, uint64_t arg, const char *arg2_name,
           uint32_t arg2);
void instant(const char *name);
// An instant with two signed args (e.g. a position).
void instant(const char *name, const char *arg_name, int32_t arg, const char *arg2_name, int32_t arg2);
void counter(const char *name, double value);  // a process-wide counter track per name
void thread_name(const char *name);            // the calling thread's track name

struct Scope {
    bool on;
    explicit Scope(const char *name) : on(g_on)
    {
        if (on) begin(name);
    }
    ~Scope()
    {
        if (on) end();
    }
    Scope(const Scope &) = delete;
    Scope &operator=(const Scope &) = delete;
};

// The render thread's frame, "Frame N": one render-task cycle (begin frame,
// scene build, publish, the stereo passes). Begin at RenderTask_BeginFrame
// (also feeds hitch detection and ends a frame left open), end at pass 2's
// end. Its GPU work is "GPU frame N" on the GPU track, with a flow from it.
void render_frame_begin();
void render_frame_end();
// Pass-1 start: where this frame's first GPU timestamp is placed (not drawn).
void gpu_anchor();
uint32_t render_frame();  // the current render frame number (0 before the first)

// One render frame's GPU segments, read back late (prof_gpu). `ticks` has
// n + 1 timestamps (segment i spans ticks[i]..ticks[i+1]). Consecutive
// segments with the same `group` (pass and target, a literal) form one slice;
// a segment with a `name` (its pixel shader, in sampled frames) is a child
// slice. Strings must live forever.
struct GpuSegment {
    const char *group;
    const char *name;  // nullptr: no child slice
    uint32_t draws;
    uint32_t pixels;   // samples that passed the depth test (occlusion query)
    bool has_pixels;
};
void gpu_frame(uint32_t frame, const uint64_t *ticks, int n, const GpuSegment *segs, uint64_t freq);

// Poller thread (render_dump), every poll: dump triggers and writing.
void poll();

} // namespace mc2vr::prof
