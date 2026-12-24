"""Triangle meshes to the engine's rigid Model: triangle strips, the stride-20 vertex layout, AREA,
PRMT, and the one-node Model around them (docs/mod_assets.md "Layout")."""
import math
import struct
from collections import Counter

from .formats import (Material, Mesh, Model, ModelInfo, HierNode, Prmg, PrmgInfo, PrimRange, Segm,
                      Stream, name_hash)

# Vertex layout and shader keys of the W8's PgDiffFP sub-meshes (18 ranges): stride 20,
# position FLOAT16_4 (w 1), texcoord FLOAT16_2, normal FLOAT16_4 (w 1); no tangent (no normal map).
DECL_PNT20 = [(0, 0, 16, 0, 0, 0), (0, 8, 15, 0, 5, 0), (0, 12, 16, 0, 3, 0), (255, 0, 17, 0, 0, 0)]
VS_KEYS_PNT20 = (0x35957B11, 0xA9EA4CF7)


def _cross(a, b):
    return [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]]


def _sub(a, b):
    return [a[i] - b[i] for i in range(3)]


def _half(x):
    return struct.unpack("<e", struct.pack("<e", x))[0]


# ---------------------------------------------------------------------------------------------
# Triangle lists to strips
# ---------------------------------------------------------------------------------------------
#
# Winding: triangles come in counter-clockwise seen from the front (glTF's rule; cross(b - a, c - a)
# points out). In a strip s, triangle k is (s[k], s[k+1], s[k+2]) for even k and (s[k+1], s[k],
# s[k+2]) for odd k, which keeps every triangle's winding: the stock strips' convention (an even
# strip triangle's cross(b - a, c - a) faces out).

def strip_triangles(idx):
    """The front-wound, non-degenerate triangles of a strip index list."""
    out = []
    for k in range(len(idx) - 2):
        a, b, c = idx[k:k + 3]
        if a == b or b == c or a == c:
            continue
        out.append((a, b, c) if k % 2 == 0 else (b, a, c))
    return out


def _canon(t):
    """A triangle's rotation starting at its smallest index (same winding)."""
    k = t.index(min(t))
    return t[k:] + t[:k]


def stripify(tris):
    """Greedy strips over a triangle list (each triangle exactly once, winding kept). Each strip
    starts at an unused triangle with the fewest unused neighbours, tries its three rotations and
    keeps the longest walk; the walk continues across the edge (s[-2], s[-1]) the next strip
    position requires: directed u -> v at an even position, v -> u at an odd one."""
    tris = [tuple(t) for t in tris if len(set(t)) == 3]
    edge = {}                                   # directed edge (a, b) -> [(triangle, third vertex)]
    for i, (a, b, c) in enumerate(tris):
        for e, x in (((a, b), c), ((b, c), a), ((c, a), b)):
            edge.setdefault(e, []).append((i, x))
    used = [False] * len(tris)

    def neighbours(i):
        a, b, c = tris[i]
        return sum(1 for e in ((b, a), (c, b), (a, c)) for j, _ in edge.get(e, ()) if not used[j])

    def walk(s, mark):
        taken = [] if not mark else None
        while True:
            u, v = s[-2], s[-1]
            e = (u, v) if (len(s) - 2) % 2 == 0 else (v, u)
            nxt = next(((j, x) for j, x in edge.get(e, ()) if not used[j] and (mark or j not in taken)), None)
            if nxt is None:
                return s
            j, x = nxt
            if mark:
                used[j] = True
            else:
                taken.append(j)
            s.append(x)

    strips = []
    order = sorted(range(len(tris)), key=neighbours)
    for i in order:
        if used[i]:
            continue
        used[i] = True
        a, b, c = tris[i]
        best = max(((a, b, c), (b, c, a), (c, a, b)), key=lambda r: len(walk(list(r), False)))
        strips.append(walk(list(best), True))
    return strips


def join_strips(strips):
    """One index list, strips joined with degenerate triangles; each strip starts on an even
    position so its parity (and so its winding) is kept."""
    out = []
    for s in strips:
        if out:
            if len(out) % 2:
                out.append(out[-1])
            out += [out[-1], s[0]]
        out += s
    return out


def triangles_to_strip(tris):
    idx = join_strips(stripify(tris))
    src = Counter(_canon(tuple(t)) for t in tris if len(set(t)) == 3)
    assert Counter(_canon(t) for t in strip_triangles(idx)) == src, "strip conversion lost or turned a triangle"
    return idx


# ---------------------------------------------------------------------------------------------
# The Model
# ---------------------------------------------------------------------------------------------

class RigidMesh:
    """Engine-space vertices (position, uv, unit normal) and front-wound triangles, one material."""

    def __init__(self, verts=None, tris=None):
        self.verts, self.tris = verts or [], tris or []

    def scaled(self, s):
        return RigidMesh([([x * s for x in p], uv, n) for p, uv, n in self.verts], list(self.tris))


def build_model(name, mesh, material):
    """A Model laid out as the stock one-node props without collision (vz.wad c30001 E55C541A,
    resident2 58B3F137: INFO, HIER, MTRL, SEGM, GEOM{INFO, INDX, MESH{INFO, PRMG{INFO, STRM, AREA,
    IBUF, PRMT}}}), with the one-LOD-set INFO values of resident2's single-node props (17893A0B).
    `material`: a serialized PgMaterial (bytes)."""
    h = name_hash(name.encode())
    idx = triangles_to_strip(mesh.tris)
    verts = mesh.verts
    if len(verts) >= 0x10000:
        raise ValueError(f"{name}: {len(verts)} vertices (u16 indices: at most 65535)")
    vdata = bytearray()
    for p, uv, n in verts:
        vdata += struct.pack("<4e2e4e", p[0], p[1], p[2], 1.0, uv[0], uv[1], n[0], n[1], n[2], 1.0)
    mn = [min(v[0][k] for v in verts) for k in range(3)]
    mx = [max(v[0][k] for v in verts) for k in range(3)]
    centre = [(mn[k] + mx[k]) / 2 for k in range(3)]
    radius = math.dist(mn, mx) / 2
    # AREA: one half-float per strip triangle, its area (0 for the degenerates)
    hp = [[_half(x) for x in v[0]] for v in verts]
    areas = []
    for t in range(len(idx) - 2):
        a, b, c = idx[t:t + 3]
        cr = _cross(_sub(hp[b], hp[a]), _sub(hp[c], hp[a]))
        areas.append(0.0 if len({a, b, c}) < 3 else 0.5 * math.sqrt(sum(x * x for x in cr)))
    prims = len(idx) - 2
    used = sorted(set(idx))
    rng = PrimRange(material=0, start_index=0, prim_count=prims, min_index=used[0],
                    max_index=used[-1], vertex_count=used[-1] - used[0] + 1)
    pg = Prmg()
    pg.info = PrmgInfo(range_count=1, merged_count=1, blend_shape_count=0,
                       vs_key0=VS_KEYS_PNT20[0], vs_key1=VS_KEYS_PNT20[1],
                       sphere=centre + [radius], bbox=mn + mx)
    st = Stream()
    st.kid_tags, st.n_elems, st.stride, st.count = ["info", "decl", "data"], len(DECL_PNT20), 20, len(verts)
    st.decl, st.data = DECL_PNT20, bytes(vdata)
    pg.stream = st
    pg.area = (prims, struct.pack("<%de" % prims, *areas))
    pg.ibuf = (len(idx), struct.pack("<%dH" % len(idx), *idx))
    pg.ranges, pg.merged = [rng], [PrimRange.unpack(rng.pack())]   # one range: merged = a copy
    pg.items = [("INFO", None), ("STRM", None), ("AREA", None), ("IBUF", None), ("PRMT", None)]
    m_mesh = Mesh()
    m_mesh.items = [("INFO", None), ("PRMG", pg)]
    m = Model()
    m.info = ModelInfo(version=0x39, bbox=mn + mx, flags=0x290, node_count=1, material_count=1,
                       segm_count=1, slot_count=1, u30=0, lod_set_count=1, f38=30.0, f3c=5.0,
                       u40=0, lod_masks=[0, 0, 1, 0])
    ident = [1.0, 0.0, -0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0]
    m.nodes = [HierNode(hash=h, flag=1, first_child=-1, parent=-1, next_sibling=-1, pad=0,
                        local=ident, inv_bind=[1.0 if i % 5 == 0 else 0.0 for i in range(16)],
                        bbox=mn + [1.0] + mx + [1.0])]
    mat = Material(material)
    assert mat.end == len(material)
    m.materials = [mat]
    m.segm = [Segm(node=0, slot=0, lod_mask=1)]
    m.slots = [0]
    m.geom_items = [("INFO", None), ("INDX", None), ("MESH", m_mesh)]
    m.items = [("INFO", None), ("HIER", None), ("MTRL", None), ("SEGM", None), ("GEOM", None)]
    return h, m


def check_geometry(m):
    """Sanity of one of our models: index range, strip winding vs the vertex normals, AREA, bbox."""
    pg = m.meshes()[0].prmgs()[0]
    st = pg.stream
    V = [struct.unpack_from("<4e2e4e", st.data, st.stride * i) for i in range(st.count)]
    I = struct.unpack("<%dH" % pg.ibuf[0], pg.ibuf[1])
    r = pg.ranges[0]
    assert max(I) == r.max_index == st.count - 1 and min(I) == r.min_index == 0
    assert r.prim_count == len(I) - 2 == pg.area[0]
    tris = strip_triangles(I)
    front = 0
    for a, b, c in tris:
        P = [V[k] for k in (a, b, c)]
        cr = _cross(_sub(P[1][:3], P[0][:3]), _sub(P[2][:3], P[0][:3]))
        nrm = [sum(P[k][6 + j] for k in range(3)) for j in range(3)]
        front += sum(cr[j] * nrm[j] for j in range(3)) > 0
    mn = [min(v[k] for v in V) for k in range(3)]
    mx = [max(v[k] for v in V) for k in range(3)]
    return dict(verts=st.count, indices=len(I), triangles=len(tris), front_facing=front,
                bbox=[round(x, 4) for x in mn + mx])
