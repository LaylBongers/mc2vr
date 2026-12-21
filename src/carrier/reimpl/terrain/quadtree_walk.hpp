// Terrain_QuadtreeWalk (0x0049ff70) and its closure — reimplementation.
//
// STATUS: transcribed from the disassembly (2026-12-21); not live-verified yet.
// Ghidra plates: the functions below. Notes: docs/profiling.md (why: the leaf
// decode count sets the frame's headroom in VR).
// Original: EAX = output cursor (returned), stack (end, tile, planes), caller
// pops; no static callers (reached from SecuROM-mutated terrain pass code).
// Entry: game/terrain.hpp's declaration (hooks/reimpl.cpp).
//
// The closure, all called only from here except where noted:
//   Terrain_QuadtreeWalk          0x0049ff70  the walk over an explicit node stack
//   Terrain_ClassifyBoxVsPlanes   0x0049fac0  ECX = box, EAX = planes
//   Terrain_QuadtreeEmitSubtree   0x004a00f0  EAX = node, ECX = cursor, stack (end, tile)
//   TerrainNode_PushChildren      0x0049fdd0  EAX = node, stack (child slot, tile), ret 8.
//       Also called by FUN_004a2c70 and FUN_004a2d40, so the original stays
//       in place (not replaced); ours is a copy. A SecuROM gate: its prologue,
//       JMP [0x024d3678], whose native forwarder (0x004bed1e) runs one stolen
//       instruction, EAX = [EBP+EAX*4+0x144] (the level's split axis), and
//       jumps to TerrainNode_PushChildren_Body 0x0049fdea.
//   TerrainNode_DecodeSplit       0x0049f610  ESI = parent box, EDI = box1, stack
//                                             (box0, axis, bits, width, bit pos), ret 0x14
//   TerrainNode_DecodeLeafBox     0x0049f760  EAX = tile, stack (node, out, flag mask), ret 0xc.
//       A SecuROM gate: forwarder 0x00565186 runs EDX = [EAX+ECX*4+0x90]
//       and returns to TerrainNode_DecodeLeafBox_Body 0x0049f77b.
//
// Calls (original): __aullshr (0x00a74c00) per bit field; native 64-bit
// shifts here, with its semantics (count byte >= 64 gives 0).
// Writes: the output entries only (the walkers' node stacks and boxes are
// locals). Reads the tile, the planes and g_TerrainDequantScale.
// Floats: the plane test and the split step are scalar SSE, as in the
// original; the dequantization (leaf box, split positions) is x87 in the
// original and long double here, so it rounds under the thread's x87
// precision control like the original (seen 0x007f and 0x027f).
// Deviations: none intended. The node stacks hold 32 nodes (the originals'
// frames hold 23; deeper would have overrun them).
//
// Instrumentation (debug_trace): a "Terrain_QuadtreeWalk" slice for the first
// kTerrainWalkSlicesPerFrame walks each frame with the walk's leaf decodes
// ("leaves"); per-frame totals for prof_scopes' counters.
#pragma once

#include <cstdint>

namespace mc2vr::game {
struct TerrainLeafEntry;
struct TerrainTile;
struct TerrainPlane;
}

namespace mc2vr::reimpl {

game::TerrainLeafEntry *Terrain_QuadtreeWalk(game::TerrainLeafEntry *out, game::TerrainLeafEntry *end,
                                             const game::TerrainTile *tile, const game::TerrainPlane *planes);

// The walks' totals since the last call (prof_scopes::on_frame_begin, once
// per render frame); counted only with debug_trace on.
struct TerrainWalkFrameStats {
    uint32_t walks;
    uint32_t decodes;  // TerrainNode_DecodeLeafBox calls, both walkers
    int64_t ticks;     // QPC ticks inside the walks
};
TerrainWalkFrameStats terrain_walk_take_frame_stats();

} // namespace mc2vr::reimpl
