// SpatialGrid_RasterizeTriangle (0x00469c00) and Triangle2D_Grow
// (0x004696e0) — reimplementation.
//
// STATUS: transcribed from the disassembly (0x00469c00-0x00469f6b,
// 0x004696e0-0x00469bfc) 2026-12-25. Live-verified, clip, miter-limited
// growth and capacity cap together (2026-12-25: no props
// lost through the pitch band in the HMD, no candidates dropped). Ghidra
// plates: SpatialGrid_RasterizeTriangle, Triangle2D_Grow. Notes:
// docs/reverse_engineering/spatial_grid.md, docs/culling.md.
// Original: stdcall(grid, out, typeMask, count), ret 0x10, returns the new
// count. Callers: SpatialGrid_GatherFrustumCandidates (0x00467b76), six
// sites, once per footprint triangle written to grid->triangle. Entry:
// game/scene_objects.hpp's declaration (hooks/reimpl.cpp). Triangle2D_Grow's
// only caller is this function: ours calls our growth, the original's is
// unused.
//
// Grows grid->triangle by 1.2 cells (Triangle2D_Grow), covers the grown
// polygon's cells and appends each cell's objects
// that lack typeMask's bit in RenderObject::flags14 to out[count..], setting
// the bit (SpatialGrid_AppendCellObjects 0x00469f70, transcribed here: a
// 22-instruction leaf per cell); then the overflow list the same way.
//
// Writes directly: out[], RenderObject::flags14 (typeMask's bit).
//
// Fixes (as the original's source would have them):
// the original clamps each grown vertex's cell to the grid on its own, which
// deforms a triangle reaching off the grid instead of cutting it: the far
// corners leave the grid at every pitch, and in a pitch band in the HMD
// (docs/culling.md) the dropped cells are the ones next to the camera, so
// props vanish in a sweep. Ours clips the grown polygon to the grid, fans it
// and runs the original's fill per triangle. The growth's mitre at a sliver's
// sharp corner (kilometres, or non-finite) is bevelled past a miter limit;
// degenerate triangles grow to a finite polygon. Triangles inside the grid
// get the original's cells, in its order. The out buffer (0x1000 entries at
// every caller, unchecked in the original) is capped.
#pragma once

#include <cstdint>

namespace mc2vr::game {
struct RenderObject;
struct SpatialGrid;
}

namespace mc2vr::reimpl {

int32_t SpatialGrid_RasterizeTriangle(game::SpatialGrid *grid, game::RenderObject **out, uint32_t typeMask,
                                      int32_t count);

// Per 10 s window: a "gridquery:" warning if the candidate cap dropped
// objects, else nothing.
void grid_query_report_window();

} // namespace mc2vr::reimpl
