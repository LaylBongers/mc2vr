// Terrain_QuadtreeWalk and its closure (quadtree_walk.hpp): transcribed from
// the disassembly of each original, register for register where float order
// matters. The x87 blocks are long double math.

#include "reimpl/terrain/quadtree_walk.hpp"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <string>
#include <unordered_map>

#include "debug/prof.hpp"
#include "game/terrain.hpp"
#include "qpc.hpp"

namespace mc2vr::reimpl {

using game::TerrainLeafEntry;
using game::TerrainNode;
using game::TerrainPlane;
using game::TerrainTile;
using game::g_TerrainDequantScale;

namespace {

constexpr int kStackNodes = 32;  // the originals' frames hold 23
constexpr uint32_t kLeafFlagMask = 2;  // both walkers pass 2 to TerrainNode_DecodeLeafBox

std::atomic<uint32_t> g_decodes{0};

// debug_trace: each walk's slice is named after its tile, "terrain tile (x, z)"
// = the root box centre in metres, so a dump shows where the leaves come from.
// The names live for the run (the trace keeps pointers); render thread only.
// Tiles stream in and out, so a cached name is kept only while the tile at
// that address still has the same centre.
struct TileName {
    int x, z;
    const char *name;
};
std::unordered_map<const TerrainTile *, TileName> g_tile_names;
std::deque<std::string> g_tile_name_store;

const char *tile_name(const TerrainTile *tile)
{
    const float *b = tile->root.box;
    const int x = (int)((b[0] + b[3]) * 0.5f), z = (int)((b[2] + b[5]) * 0.5f);
    TileName &t = g_tile_names[tile];
    if (t.name == nullptr || t.x != x || t.z != z) {
        char buf[64];
        std::snprintf(buf, sizeof buf, "terrain tile (%d, %d)", x, z);
        g_tile_name_store.emplace_back(buf);
        t = TileName{x, z, g_tile_name_store.back().c_str()};
    }
    return t.name;
}

// An n-bit field at bit `pos` of the MSB-first buffer: the original's
// __aullshr on (word[pos/32] : word[pos/32 + 1]) by the byte (64 - pos%32 - n),
// masked with (1 << n%32) - 1.
uint32_t read_bits(const uint32_t *bits, uint32_t pos, uint32_t n)
{
    const uint32_t w = pos >> 5;
    const uint64_t v = ((uint64_t)bits[w] << 32) | bits[w + 1];
    const uint8_t shift = (uint8_t)(64 - (pos & 31) - n);
    const uint32_t r = shift >= 64 ? 0 : (uint32_t)(v >> shift);
    return r & ((1u << (n & 31)) - 1);
}

// Terrain_ClassifyBoxVsPlanes (0x0049fac0): per plane s = +1 when the box is
// entirely on the positive side, -1 when entirely on the negative side, else
// 0. Returns +1 if every s is +1, -1 if any is -1, else 0.
int32_t Terrain_ClassifyBoxVsPlanes(const float *box, const TerrainPlane *planes)
{
    const float hx = (box[3] - box[0]) * 0.5f;  // [0x00bbb98c]
    const float hy = (box[4] - box[1]) * 0.5f;
    const float hz = (box[5] - box[2]) * 0.5f;
    const float cz = box[2] + hz;
    const float cy = box[1] + hy;
    const float cx = box[0] + hx;
    int32_t any = 0, all = -1;
    for (int i = 0; i < game::kTerrainPlanes; i++) {
        const TerrainPlane &p = planes[i];
        const float r = (p.abs[2] * hz + p.abs[1] * hy) + p.abs[0] * hx;
        const float dist = ((p.n[2] * cz + p.n[1] * cy) + p.n[0] * cx) + p.d;
        const int32_t s = (int32_t)(r - dist < 0.0f) - (int32_t)(dist + r < 0.0f);
        any |= s;
        all &= -s;
    }
    return (int32_t)(all < 0) - (int32_t)(any < 0);
}

// TerrainNode_DecodeSplit (0x0049f610): splits `in` along `axis` at the
// width-bit field q: box0 keeps the lower part up to min + (q+1)*step, box1
// the upper part from min + q*step (step = extent * 1/(2^width - 1)).
void TerrainNode_DecodeSplit(const float *in, float *box0, float *box1, uint32_t axis, const uint32_t *bits,
                             uint32_t width, uint32_t pos)
{
    const uint32_t q = read_bits(bits, pos, width);
    const float lo = in[axis];
    const float step = (in[axis + 3] - lo) * g_TerrainDequantScale::at(width);  // SSE
    for (int i = 0; i < 6; i++) {
        box0[i] = in[i];
        box1[i] = in[i];
    }
    box0[axis + 3] = (float)((long double)(uint32_t)(q + 1) * (long double)step + (long double)lo);  // x87
    box1[axis] = (float)((long double)step * (long double)q + (long double)lo);
}

// TerrainNode_PushChildren (0x0049fdd0 + gate forwarder 0x004bed1e + body
// 0x0049fdea): writes the first child to `child0` (the next stack slot) and
// the second over `node`, so the walker continues with the first.
void TerrainNode_PushChildren(TerrainNode *node, TerrainNode *child0, const TerrainTile *tile)
{
    const uint32_t axis = tile->splitAxis[node->level];  // the gate's stolen instruction
    const uint32_t width = tile->splitBits[axis];
    float box0[6], box1[6];
    TerrainNode_DecodeSplit(node->box, box0, box1, axis, tile->bits, width, node->bitPos);

    const uint32_t level = node->level + 1;
    const uint32_t f1c = node->f1c, f20 = node->f20, f24 = node->f24, f28 = node->f28;
    const uint32_t mask = f28 == 0 ? 0u : ~0u;
    const uint32_t c28 = ((f28 - width) >> 1) & mask;
    const uint32_t c24 = ((f24 + 1) >> 1) & mask;
    const uint32_t pos = node->bitPos + width;
    const uint32_t a1c = (f1c + 1) >> 1, a20 = f20 >> 1;

    for (int i = 0; i < 6; i++) child0->box[i] = box0[i];
    child0->level = level;
    child0->f1c = a1c;
    child0->f20 = a20;
    child0->f24 = c24;
    child0->f28 = c28;
    child0->bitPos = pos;

    for (int i = 0; i < 6; i++) node->box[i] = box1[i];
    node->level = level;
    node->f1c = f1c >> 1;
    node->f20 = (f20 + 1) >> 1;
    node->f24 = f24 >> 1;
    node->f28 = c28;
    node->bitPos = tile->skipPerF20 * a20 +
                   (tile->skipPerF24 * c24 + pos + (a1c - a20) * tile->skipPerF1c) + c28;
}

// TerrainNode_DecodeLeafBox (0x0049f760 + forwarder 0x00565186 + body
// 0x0049f77b): a leaf's fields at its bit position: a 4-bit flag nibble,
// x/y/z quantized within the node box at the level's widths, a 4-bit w
// (/15). Returns whether the flags have a bit of `mask`.
bool TerrainNode_DecodeLeafBox(const TerrainTile *tile, const TerrainNode *node, float *out, uint32_t mask)
{
    const uint32_t level = node->level;
    const uint32_t wx = tile->leafBitsX[level], wy = tile->leafBitsY[level], wz = tile->leafBitsZ[level];
    const uint32_t *bits = tile->bits;
    uint32_t pos = node->bitPos;
    const uint32_t flags = read_bits(bits, pos, 4);
    pos += 4;
    const uint32_t qx = read_bits(bits, pos, wx);
    pos += wx;
    const uint32_t qy = read_bits(bits, pos, wy);
    pos += wy;
    const uint32_t qz = read_bits(bits, pos, wz);
    pos += wz;
    const uint32_t qw = read_bits(bits, pos, 4);

    // x87: min + ((max - min) * scale[width]) * q, rounded to float on store.
    const float *b = node->box;
    out[0] = (float)((long double)b[0] +
                     ((long double)b[3] - (long double)b[0]) * (long double)g_TerrainDequantScale::at(wx) *
                         (long double)qx);
    out[1] = (float)((long double)b[1] +
                     ((long double)b[4] - (long double)b[1]) * (long double)g_TerrainDequantScale::at(wy) *
                         (long double)qy);
    out[2] = (float)((long double)b[2] +
                     ((long double)b[5] - (long double)b[2]) * (long double)g_TerrainDequantScale::at(wz) *
                         (long double)qz);
    out[3] = (float)((long double)qw * (long double)g_TerrainDequantScale::at(4));  // [0x00b9c548]
    return (flags & mask) != 0;
}

// The walkers' leaf emission: 6 entries, w advanced by +1 [0x00b9b664],
// +2 [0x00b92874], -1 (SSE).
TerrainLeafEntry *emit_leaf(TerrainLeafEntry *out, const float *b)
{
    const float w1 = b[3] + 1.0f;
    const float w2 = w1 + 2.0f;
    const float w3 = w2 - 1.0f;
    out[0] = {b[0], b[1], b[2], b[3]};
    out[1] = {b[0], b[1], b[2], b[3]};
    out[2] = {b[0], b[1], b[2], w1};
    out[3] = {b[0], b[1], b[2], w2};
    out[4] = {b[0], b[1], b[2], w3};
    out[5] = {b[0], b[1], b[2], w3};
    return out + 6;
}

// A leaf on top of a walker's stack: decoded, emitted if visible and the
// cursor hasn't passed the end.
TerrainLeafEntry *walk_leaf(TerrainLeafEntry *out, TerrainLeafEntry *end, const TerrainTile *tile,
                            const TerrainNode *node, uint32_t &decodes)
{
    float box[4];
    decodes++;
    if (TerrainNode_DecodeLeafBox(tile, node, box, kLeafFlagMask) && out <= end) {
        out = emit_leaf(out, box);
    }
    return out;
}

bool is_leaf(const TerrainNode &n)
{
    return n.f24 + n.f28 == 0;
}

// Terrain_QuadtreeEmitSubtree (0x004a00f0): the walk without plane tests,
// for a subtree entirely inside.
TerrainLeafEntry *Terrain_QuadtreeEmitSubtree(const TerrainNode *root, TerrainLeafEntry *out, TerrainLeafEntry *end,
                                              const TerrainTile *tile, uint32_t &decodes)
{
    TerrainNode stack[kStackNodes];
    stack[0] = *root;
    int top = 0;
    while (top >= 0) {
        TerrainNode &n = stack[top];
        if (!is_leaf(n)) {
            TerrainNode_PushChildren(&n, &stack[top + 1], tile);
            top++;
        } else {
            out = walk_leaf(out, end, tile, &n, decodes);
            top--;
        }
    }
    return out;
}

} // namespace

TerrainLeafEntry *Terrain_QuadtreeWalk(TerrainLeafEntry *out, TerrainLeafEntry *end, const TerrainTile *tile,
                                       const TerrainPlane *planes)
{
    const bool trace = prof::enabled();
    const int64_t t0 = trace ? qpc::now() : 0;
    uint32_t decodes = 0;

    TerrainNode stack[kStackNodes];
    stack[0] = tile->root;
    int top = 0;
    while (top >= 0) {
        TerrainNode &n = stack[top];
        if (is_leaf(n)) {
            out = walk_leaf(out, end, tile, &n, decodes);
            top--;
            continue;
        }
        const int32_t c = Terrain_ClassifyBoxVsPlanes(n.box, planes);
        if (c > 0) {
            out = Terrain_QuadtreeEmitSubtree(&n, out, end, tile, decodes);
            top--;
        } else if (c == 0) {
            TerrainNode_PushChildren(&n, &stack[top + 1], tile);
            top++;
        } else {
            top--;
        }
    }

    if (trace) {
        const int64_t t1 = qpc::now();
        g_decodes.fetch_add(decodes, std::memory_order_relaxed);
        prof::slice(tile_name(tile), t0, t1, "leaves", decodes);
    }
    return out;
}

uint32_t terrain_walk_take_frame_decodes()
{
    return g_decodes.exchange(0, std::memory_order_relaxed);
}

} // namespace mc2vr::reimpl
