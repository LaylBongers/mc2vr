// The terrain quadtree culling walk Terrain_QuadtreeWalk (0x0049ff70) and its
// closure: the node and tile layouts they read, the plane set, the emitted
// entries, the dequantization table. Source of truth: the Ghidra plates of
// Terrain_QuadtreeWalk, Terrain_ClassifyBoxVsPlanes, Terrain_QuadtreeEmitSubtree,
// TerrainNode_PushChildren(_Body), TerrainNode_DecodeSplit and
// TerrainNode_DecodeLeafBox(_Body) (docs/profiling.md).
#pragma once

#include <cstddef>
#include <cstdint>

#include "game/function.hpp"
#include "game/global.hpp"

namespace mc2vr::game {

// ---- the walk's node (0x30), on the walkers' explicit stacks ---------------------------
// The root is the tile's first 0x30 bytes. A node is a leaf when f24 + f28
// == 0 (32-bit wrap). f1c..f28 are per-subtree counts the split halves for
// its children (TerrainNode_PushChildren); their meaning beyond that isn't
// read.
struct TerrainNode {
    float box[6];          // +0x00: min xyz, max xyz
    uint32_t level;        // +0x18: depth, indexes the tile's per-level tables
    uint32_t f1c;          // +0x1c
    uint32_t f20;          // +0x20
    uint32_t f24;          // +0x24
    uint32_t f28;          // +0x28
    uint32_t bitPos;       // +0x2c: the node's bit position in TerrainTile::bits
};
static_assert(sizeof(TerrainNode) == 0x30 && offsetof(TerrainNode, level) == 0x18 &&
              offsetof(TerrainNode, f1c) == 0x1c && offsetof(TerrainNode, f24) == 0x24 &&
              offsetof(TerrainNode, f28) == 0x28 && offsetof(TerrainNode, bitPos) == 0x2c);

// ---- the terrain tile (partial) ----------------------------------------------------------
// Filled by the tile loader at 0x004a0240 from its stream. Per-level tables
// have 21 entries.
struct TerrainTile {
    TerrainNode root;               // +0x000
    uint32_t skipPerF1c;            // +0x030: PushChildren's second child's bit offset per
    uint32_t skipPerF20;            // +0x034:   (f1c+1)/2 - f20/2, f20/2 and the
    uint32_t skipPerF24;            // +0x038:   first child's f24 (see PushChildren)
    uint32_t leafBitsX[21];         // +0x03c: a leaf's quantized x width, per level
    uint32_t leafBitsY[21];         // +0x090: y
    uint32_t leafBitsZ[21];         // +0x0e4: z
    uint32_t splitBits[3];          // +0x138: a split's quantized width, per axis
    uint32_t splitAxis[21];         // +0x144: the split axis (0..2), per level
    const uint32_t *bits;           // +0x198: the packed bit buffer (MSB first)
};
static_assert(offsetof(TerrainTile, skipPerF1c) == 0x30 && offsetof(TerrainTile, skipPerF24) == 0x38 &&
              offsetof(TerrainTile, leafBitsX) == 0x3c && offsetof(TerrainTile, leafBitsY) == 0x90 &&
              offsetof(TerrainTile, leafBitsZ) == 0xe4 && offsetof(TerrainTile, splitBits) == 0x138 &&
              offsetof(TerrainTile, splitAxis) == 0x144 && offsetof(TerrainTile, bits) == 0x198);

// ---- the plane set (4 x 0x20), from Terrain_BuildFrustumPlaneSet --------------------------
// abs: |normal| (the box radius along the normal is abs . half extents).
struct TerrainPlane {
    float n[3];
    float d;
    float abs[3];
    float pad;
};
static_assert(sizeof(TerrainPlane) == 0x20);
constexpr int kTerrainPlanes = 4;

// ---- the walk's output: 6 per visible leaf (0x60 bytes) ------------------------------------
// The leaf's decoded (x, y, z, w) six times, w offset by 0, 0, +1, +3, +2, +2.
struct TerrainLeafEntry {
    float x, y, z, w;
};
static_assert(sizeof(TerrainLeafEntry) == 0x10);

// ---- globals ---------------------------------------------------------------------------
// [n] = 1 / (2^n - 1) for n = 1..30 ([0] = 0): dequantizes an n-bit field to
// 0..1. Followed by pi at 0x00b9c5b4.
using g_TerrainDequantScale = GlobalArray<float, 0x00b9c538u, 31>;

// The walk: EAX = the output cursor (returned, advanced by 6 entries per
// emitted leaf), then on the stack the output end (a leaf is emitted while
// cursor <= end), the tile, the plane set; caller pops (ret). No static
// callers: reached from SecuROM-mutated terrain pass code. Reimplemented
// (reimpl/terrain/quadtree_walk.hpp); this declares its entry.
inline constexpr Function<TerrainLeafEntry *(TerrainLeafEntry *out, TerrainLeafEntry *end, const TerrainTile *tile,
                                             const TerrainPlane *planes)>
    Terrain_QuadtreeWalk{"Terrain_QuadtreeWalk", 0x0049ff70u, {EAX, STK, STK, STK}};

} // namespace mc2vr::game
