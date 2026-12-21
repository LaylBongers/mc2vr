// debug_trace_samples=on|<Hz>: CPU stack samples of the traced game threads
// (render, update) for debug_trace (docs/profiling.md), written as Perfetto
// StreamingProfilePackets: samples on the thread tracks and a flame graph for
// any selected range.
//   - A sampler thread suspends each target briefly (default 1000 Hz), reads
//     its context and copies the top of its stack, and resumes it. Nothing that
//     could take a lock runs while a target is suspended (the stack bounds come
//     from its TEB, read once).
//   - Stack walk without frame pointers (the game's code mostly omits them):
//     after the leaf, a stack word is a caller frame only if it is a return
//     address into the game whose call instruction is a direct call to the
//     function of the frame below (or an indirect call, which can't be
//     checked). Outside the game (the carrier, DXVK, Wine) the leaf is its
//     module and the walk resumes at the first game return address.
//   - Names at dump time (poller thread) from data/mercenaries2_functions.tsv
//     next to the carrier (tools/ghidra_export_functions.py); without it,
//     addresses.
// Costs each target a suspend/resume per sample (tens of microseconds under
// Wine).
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace mc2vr::prof_samples {

bool set_enabled(const char *value);  // debug_trace_samples
bool enabled();
void add_current_thread();  // a traced thread names itself (prof::thread_name)

// For the trace writer: samples since t_min (QPC), leaf first.
struct Sample {
    int64_t t;
    uint32_t tid;
    std::vector<uint32_t> pcs;
};
void snapshot(int64_t t_min, std::vector<Sample> &out);
// A frame's name for the flame graph: the game function containing pc, or the
// module ("[d3d9.dll]") outside the game.
std::string frame_name(uint32_t pc);

} // namespace mc2vr::prof_samples
