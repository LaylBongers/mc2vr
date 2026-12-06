#pragma once

#include <windows.h>
#include <d3d9.h> // types only

#include <cstdint>

// HDR eye-adaptation continuity across carrier-driven device resets
// (render-size switches, docs/render_resolution.md;
// RE: docs/reverse_engineering/hdr_adaptation.md).
//
// The engine's auto-exposure state lives in GPU surfaces of the bloom object
// (PgLtiBloom_CreateSurfaces): _AdaptiveLuminanceSurface /
// _pPrevAdaptiveLuminanceSurface (1x1 fp16 RT textures, ping-pong) and
// g_pAdaptiveDest (1x1 RT, 0x0117529c). A device Reset re-creates them at
// their initial value, so after every switch the image flashes bright and
// slowly adapts back down. The carrier saves their contents right before it
// triggers the reset and writes them into the re-created surfaces before the
// next frame renders.
namespace mc2vr::adaptation {

// Attach, before the hooks: records g_pAdaptiveDest's slot.
void init();

// The bloom object's surface creation (hooks/adaptation.cpp): where it keeps
// the adaptive-luminance pair.
void on_adaptive_slot(IDirect3DSurface9 **holder);
void on_prev_adaptive_slot(IDirect3DSurface9 **holder);

// Main thread, right before a forced device reset (surfaces still alive).
void save();

// Device Reset completed (hooks/device.cpp, after the original Reset returns).
void on_reset_done();

// Main thread, at the start of each frame's pass 1 (before any rendering):
// after a completed Reset, restores a pending save into the re-created
// surfaces.
void on_frame_begin();

// ---- Stereo: one eye adaptation per frame ----
// The post chain is emitted once per frame and replayed per pass, so the
// luminance measure and the adaptation step would run once per eye: twice the
// adaptation speed, and the RIGHT composite reading a value one step ahead of
// the LEFT's. Pass 1 measures (LEFT image) and steps; pass 2 keeps the measure
// records' streams (op 12 refreshes ColorBufferCopy after the flares) but not
// their draws, and skips the adaptation record whole (its op-22 copy must not
// re-run), so both composites read the same luminanceMap.

// Render thread, from PgLtiBloom_EmitPasses (the build, before the submit):
// the surfaces this frame's measure and adaptation records target.
void on_emit(const uint8_t *bloom);

// The post chain was emitted for the frame being submitted (valid from
// on_frame_begin to the next): false in menus and loading screens.
bool post_chain_this_frame();

// The persistent adapted luminance (the adaptation's own units: the measure of
// the authored-encoded scene), read back to the CPU each frame a few frames
// late (non-blocking), or `fallback` before the first read. The modern first
// bloom downsample weights its taps relative to it (docs/post_modern.md).
float adapted_luminance(float fallback);

enum class Replay { Normal, NoDraw, Skip };
// Per record of either pass: what the walk does with it.
Replay on_record(const uint32_t *stream, uint32_t pass);

// 10 s report line (poller thread).
void report_window();

} // namespace mc2vr::adaptation
