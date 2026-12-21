// debug_trace: scopes around game functions inside the scene build
// (docs/profiling.md), convention-agnostic: a MidHook at the function's entry
// starts the scope and swaps its return address for a stub; the stub ends the
// scope and returns to the real caller. Arguments, stack cleanup and every
// register the function returns or leaves (general, flags, XMM0-7) are
// untouched, so no prototype is needed. Not for functions that unwind
// (longjmp/SEH past their frame) or read their own return address.
//   - Per site: slices for the first kSlicesPerFrame calls of each render
//     frame (more calls would flood the ring), and per-frame counters of all
//     calls' time and count ("<name> (ms/frame)", "<name> (calls/frame)").
// Installed with debug_trace on.
#pragma once

namespace mc2vr::prof_scopes {

void install();
// RenderTask_BeginFrame (render thread, build_census's hook): the previous
// frame's counters (these sites', the occlusion GetData time), then
// prof::render_frame_begin.
void on_frame_begin();

} // namespace mc2vr::prof_scopes
