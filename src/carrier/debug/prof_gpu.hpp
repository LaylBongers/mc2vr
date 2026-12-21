// debug_trace's GPU track (docs/profiling.md): D3D9 timestamp queries at every
// segment boundary of a render frame, read back a few frames later without
// stalling and handed to prof::gpu_frame.
//   - Segments: a pass change (eye_replay), a render-target category change
//     (scene = the HDR scene buffer, main = other targets at the engine render
//     size, shadow atlas, square, other) and the carrier's own GPU work (eye
//     capture, mirror and monitor blits). Draw counts per segment.
//   - debug_trace_shaders=on: every 8th frame is also split at every pixel
//     shader change, with an occlusion query per segment (pixels that passed
//     the depth test). Shaders are named by our registry, else "PS <hash>"
//     (the bytecode's FNV-1a, tools/shader_hash.py maps it back).
// Render thread only. Inert unless debug_trace is on.
#pragma once

#include <cstdint>

#include <windows.h>
#include <d3d9.h> // types only

namespace mc2vr::prof_gpu {

bool set_shaders(const char *value);  // debug_trace_shaders=on|off
bool shaders();                       // the shader split is wanted (SetPixelShader hook)

void on_pass(uint32_t pass);  // eye_replay::set_pass entry: 1, 2, 0 (after prof::render_frame_begin)
void on_set_rt(uint32_t w, uint32_t h, IDirect3DSurface9 *surface);  // RT0 set (the game's surface)
void on_set_ps(IDirect3DPixelShader9 *ps);
void on_draw();
void carrier_begin();  // around the carrier's own GPU work
void carrier_end();
void on_reset();       // device Reset: queries are released

} // namespace mc2vr::prof_gpu
