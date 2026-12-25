// SpatialGrid_RasterizeTriangle and Triangle2D_Grow — see spatial_grid.hpp.
// Follow the originals (0x00469c00-0x00469f6b, 0x004696e0-0x00469bfc). The
// fixes are marked "Fix:".
//
// Cells: a coordinate c is in cell trunc(scale * c) + N (cvttss2si), on each
// axis, for cells 0..2N-1. In scaled units u = scale * c the grid covers
// (-N-1, N): cell N spans (-1, 1), the negative cells are shifted by one
// (truncation toward zero), as the grid's insertion has it. visit(x, z)
// gets cells in the original's order: x ascending, z ascending within.

#include "reimpl/render/spatial_grid.hpp"

#include <xmmintrin.h>

#include <atomic>
#include <cmath>
#include <cstdint>

#include "game/scene_objects.hpp"
#include "log.hpp"

namespace mc2vr::reimpl {

namespace spatial_grid {

// cvttss2si: truncation; NaN and out of range give INT32_MIN.
inline int32_t cvtt(float f) { return _mm_cvtt_ss2si(_mm_set_ss(f)); }

struct Cells {
    float scale;    // SpatialGrid::scale
    int32_t half;   // SpatialGrid::halfCells (N)
    int32_t count() const { return 2 * half; }
    int32_t of(float coord) const { return cvtt(scale * coord) + half; }  // unclamped
    int32_t clamp(int32_t c) const
    {
        c = c < 0 ? 0 : c;
        return c > count() - 1 ? count() - 1 : c;
    }
    bool contains(float coord) const
    {
        const int32_t c = of(coord);
        return c >= 0 && c <= count() - 1;
    }
};

// A convex polygon, world x/z. Double: the clips' intersections.
struct Poly {
    static constexpr int kMax = 16;  // the grown polygon (<= 10) clipped by the grid's 4 sides
    double x[kMax], z[kMax];
    int n = 0;
    void add(double px, double pz)
    {
        x[n] = px, z[n] = pz;
        n++;
    }
};

// Sutherland-Hodgman: keeps a * x + b * z <= c.
inline void clip(Poly &p, double a, double b, double c)
{
    Poly out;
    for (int i = 0; i < p.n; i++) {
        const int j = (i + 1) % p.n;
        const double si = a * p.x[i] + b * p.z[i] - c, sj = a * p.x[j] + b * p.z[j] - c;
        if (si <= 0.0) out.add(p.x[i], p.z[i]);
        if ((si <= 0.0) != (sj <= 0.0)) {
            const double t = si / (si - sj);
            out.add(p.x[i] + t * (p.x[j] - p.x[i]), p.z[i] + t * (p.z[j] - p.z[i]));
        }
    }
    p = out;
}

// ---- Triangle2D_Grow (0x004696e0) ------------------------------------------

// Bevel a corner whose mitre reaches farther than this many margins from
// the corner. A corner's mitre is (the corner's offset) / sin(half its
// angle), the offsets being margin * (|nx| + |nz|) in [1, sqrt 2] margins:
// so limit 4 (SVG's default miter limit) keeps every corner of 41.4° or more
// (of 29° or more for axis-aligned edges) exactly as the original grows it,
// equilateral and right triangles included, and only clips the slivers'
// spikes, whose length goes as 1 / angle.
constexpr float kMiterLimit = 4.0f;

struct Grown {
    Poly poly;                 // valid if !mitred
    float tri[6];              // the original's three vertices, if mitred
    bool mitred = false;       // the original's result, bit for bit
};

// Grows the triangle t (3 x {x, z}) by the margin: the Minkowski sum with
// the axis-aligned square of half-size margin, conservatively. Each edge's
// line is offset by the square's support along its normal, margin * (|nx| +
// |nz|), and the offset lines are intersected: the original's mitred
// triangle, bit for bit (scalar SSE, the original's operation order), whose
// vertex k sits at original corner k + 1. The original winds: its normals
// are (ez, -ex), outward for a positive area (the callers order every
// triangle so, 0x004687db and the five like it; area = (z2-z1)(x1-x0) -
// (z1-z0)(x2-x1)).
//
// Fix (as the original's source would have it): a sliver's mitre grows as
// 1 / its corner's angle, to kilometres or (degenerate edges: 0 / 0)
// non-finite. A corner whose mitre reaches past kMiterLimit margins, or isn't
// finite, is bevelled instead: cut by the line normal to its bisector that
// supports the corner's square, which still holds the triangle plus the
// square. That polygon is built as half-planes cut from the triangle's box
// widened by kMiterLimit margins (which bounds it, and keeps a corner whose
// bevel is undefined, a flat one, finite). A triangle of no area grows to
// its segment's (or point's) sum with the square exactly: its widened box cut
// by the two offset lines along the segment. A negative area is wound the
// other way round (never from the callers).
inline void grow(const float t[6], float m, Grown &g, bool reversed = false)
{
    g = Grown{};
    for (int i = 0; i < 6; i++) {
        if (!std::isfinite(t[i])) {
            // empty: nothing but the overflow list
            return;
        }
    }
    const float x0 = t[0], z0 = t[1], x1 = t[2], z1 = t[3], x2 = t[4], z2 = t[5];
    const float area = (z2 - z1) * (x1 - x0) - (z1 - z0) * (x2 - x1);  // the callers' test

    // The original (0x004696ec-0x00469bf4). Per edge i (vertex i to i+1):
    // the direction normalized as a vec3 (dx, 0, dz) (zero if its length is
    // 0), the normal cross((0, 1, 0), dir), the line's d = -dot(n, v_i),
    // offset by the square's support. The zero products are the original's.
    const float zero = 0.0f;
    float nx[3], nz[3], d[3], ux[3], uz[3];
    float len[3];
    {
        const float vx[3] = {x0, x1, x2}, vz[3] = {z0, z1, z2};
        for (int i = 0; i < 3; i++) {
            const int j = i == 2 ? 0 : i + 1;
            const float ex = vx[j] - vx[i], ez = vz[j] - vz[i];
            len[i] = std::sqrt(ex * ex + ez * ez);  // fsqrt, stored to float
            float dx = zero, dy = zero, dz = zero;
            if (len[i] != 0.0f) {
                const float inv = 1.0f / len[i];
                dx = inv * ex;
                dz = ez * inv;
                dy = inv * zero;
            }
            nx[i] = dz - dy * zero;
            nz[i] = dy * zero - dx;
            const float ny = dx * zero - dz * zero;
            const float di = ny * -0.0f - vx[i] * nx[i] - vz[i] * nz[i];
            const float any = std::fabs(ny) * zero;
            if (i < 2) d[i] = di - std::fabs(nx[i]) * m - any - std::fabs(nz[i]) * m;
            else d[i] = di - any - std::fabs(nz[i]) * m - std::fabs(nx[i]) * m;
            ux[i] = dx, uz[i] = dz;
        }
    }
    // Vertex k: the lines of edges k and k + 1 (Cramer).
    float out[6];
    for (int k = 0; k < 3; k++) {
        const int a = k, b = k == 2 ? 0 : k + 1;
        const float det = nz[b] * nx[a] - nz[a] * nx[b];
        out[2 * k] = (nz[a] * d[b] - nz[b] * d[a]) / det;
        out[2 * k + 1] = (nx[b] * d[a] - nx[a] * d[b]) / det;
    }

    // Fix: bevel past the miter limit (the original's result kept otherwise).
    const double lim2 = (double)kMiterLimit * m * ((double)kMiterLimit * m);
    bool sharp[3] = {false, false, false};
    const bool proper = area > 0.0f && len[0] != 0.0f && len[1] != 0.0f && len[2] != 0.0f;
    if (proper) {
        for (int k = 0; k < 3; k++) {
            const int c = k == 2 ? 0 : k + 1;  // the corner
            const double ex = (double)out[2 * k] - t[2 * c], ez = (double)out[2 * k + 1] - t[2 * c + 1];
            sharp[k] = !(ex * ex + ez * ez <= lim2);  // NaN: sharp
        }
        if (!sharp[0] && !sharp[1] && !sharp[2]) {
            for (int i = 0; i < 6; i++) g.tri[i] = out[i];
            g.mitred = true;
            return;
        }
    }

    double bx0 = x0, bx1 = x0, bz0 = z0, bz1 = z0;
    for (int i = 1; i < 3; i++) {
        bx0 = std::fmin(bx0, (double)t[2 * i]), bx1 = std::fmax(bx1, (double)t[2 * i]);
        bz0 = std::fmin(bz0, (double)t[2 * i + 1]), bz1 = std::fmax(bz1, (double)t[2 * i + 1]);
    }
    auto box = [&](double r) {
        g.poly.n = 0;
        g.poly.add(bx0 - r, bz0 - r);
        g.poly.add(bx1 + r, bz0 - r);
        g.poly.add(bx1 + r, bz1 + r);
        g.poly.add(bx0 - r, bz1 + r);
    };
    // The square's support along the unit normal (a, b).
    auto support = [&](double a, double b) { return m * (std::fabs(a) + std::fabs(b)); };

    if (area < 0.0f && !reversed) {
        // Wound the other way: reversed as the callers do (area exactly negated).
        const float r[6] = {x2, z2, x1, z1, x0, z0};
        grow(r, m, g, true);
        return;
    }
    if (proper) {
        box((double)kMiterLimit * m);
        for (int i = 0; i < 3; i++) clip(g.poly, nx[i], nz[i], -(double)d[i]);
        for (int k = 0; k < 3; k++) {
            if (!sharp[k]) continue;
            // The outward bisector: incoming direction minus outgoing.
            const int a = k, b = k == 2 ? 0 : k + 1;
            double sx = (double)ux[a] - ux[b], sz = (double)uz[a] - uz[b];
            const double sl = std::sqrt(sx * sx + sz * sz);
            if (!(sl > 1e-6)) continue;  // flat: the box bounds it
            sx /= sl, sz /= sl;
            clip(g.poly, sx, sz, sx * t[2 * b] + sz * t[2 * b + 1] + support(sx, sz));
        }
        return;
    }

    // No area: the segment between the two farthest vertices.
    int pa = 0, pb = 1;
    double best = -1.0;
    for (int i = 0; i < 3; i++) {
        const int j = i == 2 ? 0 : i + 1;
        const double ex = (double)t[2 * j] - t[2 * i], ez = (double)t[2 * j + 1] - t[2 * i + 1];
        if (ex * ex + ez * ez > best) best = ex * ex + ez * ez, pa = i, pb = j;
    }
    box(m);
    if (best > 0.0) {
        const double l = std::sqrt(best);
        const double ax = ((double)t[2 * pb + 1] - t[2 * pa + 1]) / l, az = -((double)t[2 * pb] - t[2 * pa]) / l;
        const double h = support(ax, az), dot = ax * t[2 * pa] + az * t[2 * pa + 1];
        clip(g.poly, ax, az, dot + h);
        clip(g.poly, -ax, -az, -dot + h);
    }
}

// ---- the cell cover ----------------------------------------------------------

// The original's fill (0x00469c2a-0x00469f44): each vertex to its cell,
// clamped to the grid independently; sorted by x; then per x column from the
// first vertex's to the last, z from trunc(min) to trunc(max) of two edges
// walked in float, the short edges switched at the middle vertex. Exact for
// a triangle inside the grid; outside it the clamp deforms the triangle.
template <class Visit>
void cover_stock(const float g[6], const Cells &cells, Visit &&visit)
{
    const int32_t n2 = cells.count();
    int32_t x0 = cells.clamp(cells.of(g[0])), z0 = cells.clamp(cells.of(g[1]));
    int32_t x1 = cells.clamp(cells.of(g[2])), z1 = cells.clamp(cells.of(g[3]));
    int32_t x2 = cells.clamp(cells.of(g[4])), z2 = cells.clamp(cells.of(g[5]));

    // The sort, with the original's branches (0x00469d0e-0x00469dbb): ties
    // keep their order.
    int32_t t;
    if (x0 > x1) {
        if (x2 > x0) {  // 1 0 2
            t = x0, x0 = x1, x1 = t;
            t = z0, z0 = z1, z1 = t;
        } else if (x1 > x2) {  // 2 1 0
            t = x0, x0 = x2, x2 = t;
            t = z0, z0 = z2, z2 = t;
        } else {  // 1 2 0
            const int32_t ox = x0, oz = z0;
            x0 = x1, z0 = z1;
            x1 = x2, z1 = z2;
            x2 = ox, z2 = oz;
        }
    } else if (x1 > x2) {
        if (x2 > x0) {  // 0 2 1
            t = x1, x1 = x2, x2 = t;
            t = z1, z1 = z2, z2 = t;
        } else {  // 2 0 1
            const int32_t ox = x0, oz = z0;
            x0 = x2, z0 = z2;
            x2 = x1, z2 = z1;
            x1 = ox, z1 = oz;
        }
    }

    // Two edge accumulators, lo (XMM4) and hi (XMM3), and their steps.
    float lo, hi, dlo = 0.0f, dhi = 0.0f;
    if (x0 != x1) {
        lo = hi = (float)z0;
    } else {
        lo = (float)(z0 < z1 ? z0 : z1);
        hi = (float)(z0 > z1 ? z0 : z1);
    }
    const int32_t d01 = x1 - x0;
    const float s01 = (float)(z1 - z0) / (d01 != 0 ? (float)d01 : 1.0f);
    const int32_t d02 = x2 - x0;
    const float s02 = (float)(z2 - z0) / (d02 != 0 ? (float)d02 : 1.0f);
    int32_t rem = d02;  // columns left to x2
    for (int32_t x = x0; x <= x2; x++, rem--, lo += dlo, hi += dhi) {
        if (x == x0 && d01 > 0) {
            if (z1 > z2) {
                dlo = s02;
                dhi = s01;
            } else {
                dhi = s02;
                dlo = s01;
            }
        }
        if (x == x1 && rem > 0) {
            const float r = (float)rem;
            dlo = ((float)z2 - lo) / r;
            dhi = ((float)z2 - hi) / r;
        }
        if (x < 0 || x >= n2) continue;
        const int32_t zlo = cvtt(hi > lo ? lo : hi);
        const int32_t zhi = cvtt(lo > hi ? lo : hi);
        for (int32_t z = zlo; z <= zhi; z++) {
            if (z >= 0 && z < n2) visit(x, z);
        }
    }
}

// The grown triangle's cells. The original's fill, per triangle; fix (as the
// original's source would have it): the original clamps each vertex's cell
// to the grid on its own, which deforms a triangle reaching off the grid
// instead of cutting it. A grown polygon reaching off the grid is cut to it
// first (in double, a hair inside, so every vertex's cell is in the grid and
// the fill's clamp is a no-op), then fanned into triangles for the fill. A
// mitred triangle inside the grid is filled as it is: the original's cells,
// in its order. Cells on a shared fan edge are visited twice (the append's
// type bit makes that harmless). The fill's float edge walk can end a hair
// below a vertex's row, losing an edge cell; inside the margin covers that,
// but on the grid's outer ring (beyond +-6350 m) a cut edge has no margin.
template <class Visit>
void cover(const float tri[6], float margin, const Cells &cells, Visit &&visit)
{
    Grown g;
    grow(tri, margin, g);
    if (g.mitred) {
        bool inside = true;
        for (int i = 0; i < 6; i++) inside = inside && cells.contains(g.tri[i]);
        if (inside) {
            cover_stock(g.tri, cells, visit);
            return;
        }
        g.poly.n = 0;
        for (int i = 0; i < 3; i++) g.poly.add(g.tri[2 * i], g.tri[2 * i + 1]);
    }
    Poly &p = g.poly;
    bool inside = true;
    for (int i = 0; i < p.n; i++) {
        inside = inside && cells.contains((float)p.x[i]) && cells.contains((float)p.z[i]);
    }
    if (!inside) {
        // The grid in world units, 1/64 cell inside its edges u = -N-1 and N.
        const double s = cells.scale, eps = 1.0 / 64.0;
        const double lo = (-(double)cells.half - 1.0 + eps) / s, hi = ((double)cells.half - eps) / s;
        clip(p, -1.0, 0.0, -lo);
        clip(p, 1.0, 0.0, hi);
        clip(p, 0.0, -1.0, -lo);
        clip(p, 0.0, 1.0, hi);
    }
    for (int i = 1; i + 1 < p.n; i++) {
        const float f[6] = {(float)p.x[0], (float)p.z[0], (float)p.x[i], (float)p.z[i],
                            (float)p.x[i + 1], (float)p.z[i + 1]};
        cover_stock(f, cells, visit);
    }
}

} // namespace spatial_grid

namespace {

using namespace game;

// [0x00baab38]: the growth margin in cells.
constexpr float kGrowCells = 1.2f;
// Every caller's out buffer holds exactly 0x1000 entries: Scene_EmitViewPrimitives'
// esp+0xc090..+0x10090 (view 0x00466fc7 and shadow 0x00467056; the next local
// at +0x10090, 0x00466fe3), FUN_00467830's esp+0x100 to its frame's end
// (+0x4100: 0x40f4 allocated, 3 pushes; 0x00467a59).
constexpr int32_t kOutCapacity = 0x1000;

// Objects the cap dropped (atomic: the scene build's thread isn't pinned down).
std::atomic<uint32_t> g_dropped{0};

// SpatialGrid_AppendCellObjects (0x00469f70: EDX = head, EDI = grid, SI =
// type bit, [esp+4] = out, ret 4): the list's objects without the bit, which
// it sets, so an object in several cells is appended once. Returns the new
// count.
//
// Fix (robustness, as the engine would add it): the original never checks
// the out buffer. Ours stops at its capacity and counts what it drops,
// leaving their bit clear: the bit is cleared through the list (the shadow
// candidates' 0x00467097), so a set bit off the list would stick and keep
// the object out of later queries.
int32_t append_cell_objects(const SpatialGrid &grid, int32_t head, uint32_t typeMask, RenderObject **out,
                            int32_t count)
{
    for (int32_t i = head; i >= 0; i = grid.nodes[i].next) {
        RenderObject *const obj = grid.nodes[i].obj;
        if ((obj->flags14 & typeMask) == 0) {
            if (count >= kOutCapacity) {
                g_dropped.fetch_add(1, std::memory_order_relaxed);
                continue;
            }
            out[count++] = obj;
            obj->flags14 |= (uint16_t)typeMask;
        }
    }
    return count;
}

} // namespace

int32_t SpatialGrid_RasterizeTriangle(SpatialGrid *grid, RenderObject **out, uint32_t typeMask, int32_t count)
{
    const spatial_grid::Cells cells{grid->scale, grid->halfCells};
    const int32_t n2 = cells.count();
    spatial_grid::cover(grid->triangle, grid->cellSize * kGrowCells, cells, [&](int32_t x, int32_t z) {
            count = append_cell_objects(*grid, grid->cellHeads[x + z * n2], typeMask, out, count);
        });
    count = append_cell_objects(*grid, grid->overflowHead, typeMask, out, count);

    return count;
}

void grid_query_report_window()
{
    const uint32_t dropped = g_dropped.exchange(0, std::memory_order_relaxed);
    if (dropped != 0) {
        MC2VR_LOG("gridquery: candidate buffer full (%d entries): %u objects dropped, may be missing", kOutCapacity,
                  dropped);
    }
}

} // namespace mc2vr::reimpl
