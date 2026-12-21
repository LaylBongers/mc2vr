# Frame timeline (Perfetto traces)

`debug_trace=on` is the performance tool: it records a per-frame CPU and GPU timeline and writes it as Perfetto traces (`debug/prof*.cpp`). Open a `.pftrace` at ui.perfetto.dev; the trace is processed in the browser, not uploaded. It replaced the GPU, pixel-shader and wait censuses (2026-12-21), whose 10 s averages couldn't show how one frame lines up across threads. The always-on 10 s health lines (`pace:`, `submit:`, `share window`, `stream replay`) stay. The budget it measures: [pacing.md](pacing.md).

## Why this shape

- **No PIX markers or engine profiler to hook:** no `D3DPERF_*` import, no named profiler scopes; the game-wide logger is compiled out (`VirtHook_NoOp`, 911 callers) and the stats Lua bindings return nothing. Live: `Lti_DebugPrintf` (`0x0074d520`, 289 callers, → `d3d.log` + `OutputDebugStringA`) and Havok's per-thread timer stream (compiled in, buffer probably never allocated in retail). Both are candidates for later.
- **Perfetto's format, written by hand, no SDK:** the SDK documents only MSVC/clang-cl builds; the format is protobuf, and the writer needs only track descriptors, slices, instants, counters and flows. Field numbers are from `google/perfetto` main (checked 2026-12-21).
- **CPU clock:** QPC. Current Wine derives it from `CLOCK_BOOTTIME` in 100 ns units, Perfetto's default trace clock, so a Linux system trace (CPU scheduling, amdgpu's GPU scheduler) can be merged with `trace_processor` without a clock map. Unverified: that Proton's Wine branch has the same source.
- **GPU clock kept separate:** D3D9 timestamp queries (DXVK: raw Vulkan ticks) have no CPU correlation, and calibrating them was judged fragile. GPU slices stay in the GPU's own clock, grouped by frame.

## Capture

- **Flight recorder** (`debug/prof.cpp`): per-thread lock-free rings (40-byte events, 65,536 per thread, ~15 s of the render thread); no formatting or logging on game threads. A dump writes the last `debug_trace_seconds` (default 10) from the poller thread, next to the carrier as `mc2vr_trace_<n>_<reason>.pftrace`:
  - `hitch`: 3 s after render frames run over 1.5× the median of the last 128 for 3 frames in a row; 30 s cooldown;
  - `key`: Ctrl+F11;
  - at most 8 dumps per run. Log: `trace: wrote <path> (<reason>): N events over S s, T threads, GPU anchored|absent`.
- Cost with it on: the draw-call hooks (draw counts), the wait wrappers' two QPC reads per call, the build/phase MidHooks, a timestamp query per GPU segment. `debug_trace_shaders` adds a SetPixelShader hook and, every 8th frame, a timestamp and an occlusion query per shader change.

## Tracks

- **Update thread** (`update (FrameTick)`): `pacing gate`, `FrameTick`, and inside it the phases `gameplay_census`'s markers bound (`phase: player update`, `human physics`, `animation`, `animation post`, `camera table`, each until the next marker or FrameTick's end; with only `debug_trace` on, just those five MidHooks).
- **Render thread** (`render`): a `frame` instant per render frame (pass-1 start, numbered, the flow source), `pass 1 (left)` / `pass 2 (right)`, the eye capture blits, `eye share flush`, mirror/monitor blits, `frameWait`.
- **Scene build** (`build_census`'s sites, on whichever thread runs them): `BuildSceneRecords` (arg sub-views), `PublishFrame` (arg records), instants at the `RenderTask_*` entries, counter `engine g_SceneBuildMs (ms)` (the engine's own measure of the previous build). With only `debug_trace` on, the Submit tally and GUI sites stay off.
- **OpenXR**: the calls the `submit:` line times (`waitFrame`, `beginFrame`, `acquire`, `waitImage`, `copySubmit`, `release`, `endFrame`) and `DXVK queue lock wait`, on whichever thread makes them.
- **Waits, every game thread** (`debug/prof_waits.cpp`, wrappers on the game's Sleep / SleepEx / WaitForSingleObject imports, installed at the first Present): `Sleep(0) spin` slices with the caller (consecutive Sleep(0) from one caller with gaps under 50 µs coalesced: the update thread's ~12,000-call wait on render tasks in `FUN_0087681f` is one slice), and `Sleep` / `SleepEx` / `WaitForSingleObject` over 20 µs. Threads without other instrumentation appear as `thread <tid>`. Phase and pass boundaries close an open spin so slices nest.
- **Counters:** `render frame period (ms)`, `GPU frame span (ms)`, `engine g_SceneBuildMs (ms)`.
- **GPU** (`GPU (own clock, grouped by frame)`, `debug/prof_gpu.cpp`): per render frame a `GPU frame` slice (flow from its `frame` instant) holding segments by pass × render-target category: `scene` (the HDR scene buffer, render shell `+0x3e90`), `main` (other targets at the engine render size), `shadow atlas`, `square`, `other`, `carrier` (our blits), with draw counts.
  - `debug_trace_shaders=on`: every 8th frame each segment also splits at every pixel-shader change, child slices named by our registry or `PS <hash>` (bytecode FNV-1a, `tools/shader_hash.py`), args draws and pixels (samples that passed the depth test). Perfetto's SQL over `slice` ranks shaders by time or pixels over a dump (what the census's CSV totals did).
  - Placement: one offset per dump puts the oldest frame's first GPU timestamp at its pass-1 start. Durations, gaps and order on the GPU track are exact; the horizontal position against the CPU tracks means nothing beyond frame membership.
  - Segments are chained, so a segment's span includes time the GPU waited for commands inside it (DXVK submits in batches; [pacing.md](pacing.md)). Whether the GPU was busy is the system trace's answer (below).

## OPEN

- Live: a hitch dump in the headset in the slow direction of the 2026-12-21 run ([pacing.md](pacing.md)); that the trace loads in ui.perfetto.dev and nests cleanly.
- Not yet instrumented: `LtiRenderer_BeginSubmit`'s Present and GPU drain, the record walk by category, the poser link, the HUD composite.
- System trace recipe: `tracebox` with `linux.ftrace` (sched, `gpu_scheduler`) and `linux.process_stats` around a run, merged with a dump; verify the BOOTTIME alignment against the game threads' sched slices.
- `Lti_DebugPrintf` as trace log events; Havok's timer stream (allocate the per-thread buffers, parse with `hkMonitorStreamFrameInfo`).
