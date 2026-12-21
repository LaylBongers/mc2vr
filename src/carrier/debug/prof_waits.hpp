// debug_trace's waits (docs/profiling.md): wrappers on the GAME's imports of
// Sleep / SleepEx / WaitForSingleObject turn its waits into slices on the
// calling thread's track, with the caller (return address), on every game
// thread.
//   - Back-to-back Sleep(0) calls from one caller (gaps under 50 us) become one
//     "Sleep(0) spin" slice: the update thread's ~12,000-call wait on render
//     tasks (FUN_0087681f) is one event pair. flush() ends the calling
//     thread's open spin at a phase boundary, so slices nest.
//   - Other waits under 20 us aren't traced.
// Installed at the first Present (the SecuROM loader has filled the IAT by
// then), only with debug_trace on.
#pragma once

namespace mc2vr::prof_waits {

void install();
void flush();  // the calling thread's open Sleep(0) spin, if any

} // namespace mc2vr::prof_waits
