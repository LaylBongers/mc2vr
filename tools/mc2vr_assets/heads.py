"""Which materials of a character model draw only its head: the materials a model override gives
`first_person_hidden` (docs/head_hiding.md, docs/reverse_engineering/player_models.md).

Read-only, from the model's data: every draw range (PRMT entry) of every mesh slot, classified by
what it is attached to and how its vertices are skinned:
  rigid MESH     head if a SEGM entry of its slot hangs it on a node under Bone_Head (the eyes,
                 head gear), else body
  SKIN mesh      per range, its vertices (the strip's indices) by their bone weights (the PRMG's
                 palette runs map blend index -> HIER node):
                   head  some weight on the Bone_Head subtree
                   seam  no head weight, only Bone_Neck / Bone_Chest / Bone_{L,R}Shoulder
                         (the clavicles): the neck's base, where the head mesh meets the body
                   body  any other bone
                 head range: at least one head vertex and no body vertex; seam-only and any range
                 with a body vertex count as body
A material is head-only if every range drawing it is a head range; one drawn by both is reported
as shared (splitting it is a geometry edit, not a flag).
"""
import struct
from collections import defaultdict, namedtuple

from .formats import MATERIAL_FLAG_NAMES, hash_of, material_flags_names

BONE_HEAD = hash_of("Bone_Head")    # 705C4508
SEAM_BONES = {hash_of(n) for n in ("Bone_Neck", "Bone_Chest", "Bone_LShoulder", "Bone_RShoulder")}

# One draw range: mesh slot, "rigid" / "skin", SEGM LOD mask, MTRL index, "head" / "seam" / "body",
# skin vertex counts {head, seam, body} and (min, max) height in metres (None for rigid meshes).
Range = namedtuple("Range", "slot kind lod material cls counts y")

# D3DVERTEXELEMENT9 usages / types used here
USAGE_POSITION, USAGE_BLENDWEIGHT, USAGE_BLENDINDICES = 0, 1, 2
TYPE_UBYTE4, TYPE_UBYTE4N, TYPE_FLOAT16_4 = 5, 8, 16


def _subtree(nodes, root):
    kids = defaultdict(list)
    for i, n in enumerate(nodes):
        kids[n.parent].append(i)
    out, todo = set(), [root]
    while todo:
        i = todo.pop()
        out.add(i)
        todo += kids[i]
    return out


def _skin_prmgs(chunk):
    """[(vertex weights [[(node, weight)]], vertex heights [y], ranges [(material, {vertex})])] of a
    SKIN mesh chunk (docs/reverse_engineering/asset_pipeline.md "Skinned meshes")."""
    out = []
    for p in chunk.kids:
        if p.tag != "PRMG":
            continue
        info = p.kid("INFO").data
        n_ranges, = struct.unpack_from("<I", info, 0)
        n_runs, = struct.unpack_from("<I", info, 20)
        palette = []
        for r in range(n_runs):
            first, count = struct.unpack_from("<HH", info, 24 + 4 * r)
            palette += range(first, first + count)
        weights = None
        for s in (k for k in p.kids if k.tag == "STRM"):
            n_el, stride, count = struct.unpack("<3I", s.kid("info").data)
            decl = s.kid("decl").data
            els = [struct.unpack_from("<HHBBBB", decl, 8 * i) for i in range(len(decl) // 8)]
            off = {u: (o, t) for st, o, t, _, u, ui in els if st == 0 and ui == 0}
            if USAGE_BLENDINDICES not in off:
                continue
            data = s.kid("data").data
            (oi, ti), (ow, tw), (op, tp) = off[USAGE_BLENDINDICES], off[USAGE_BLENDWEIGHT], off[USAGE_POSITION]
            assert (ti, tw, tp) == (TYPE_UBYTE4, TYPE_UBYTE4N, TYPE_FLOAT16_4), (ti, tw, tp)
            weights, ys = [], []
            for v in range(count):
                ys.append(struct.unpack_from("<4e", data, v * stride + op)[1])
                idx = data[v * stride + oi:v * stride + oi + 4]
                w = data[v * stride + ow:v * stride + ow + 4]
                weights.append([(palette[i], x) for i, x in zip(idx, w) if x])
        assert weights is not None, "SKIN PRMG without blend indices"
        ibuf = p.kid("IBUF").kid("data").data
        idx = struct.unpack("<%dH" % (len(ibuf) // 2), ibuf)
        prmt = p.kid("PRMT").data
        ranges = []
        for r in range(n_ranges):
            mat, start, prims = struct.unpack_from("<IIH", prmt, 16 * r)
            ranges.append((mat, set(idx[start:start + prims + 2])))
        out.append((weights, ys, ranges))
    return out


def classify(model):
    """[Range] for every draw range of `model` (a formats.Model), in GEOM order."""
    nodes = model.nodes
    heads = [i for i, n in enumerate(nodes) if n.hash == BONE_HEAD]
    if len(heads) != 1:
        raise ValueError(f"{len(heads)} Bone_Head nodes")
    head = _subtree(nodes, heads[0])
    seam = {i for i, n in enumerate(nodes) if n.hash in SEAM_BONES}
    segm = defaultdict(list)   # slot -> [node]
    lods = defaultdict(int)    # slot -> LOD mask
    for s in model.segm:
        segm[s.slot].append(s.node)
        lods[s.slot] |= s.lod_mask
    out = []
    mesh_children = [(t, o) for t, o in model.geom_items if t not in ("INFO", "INDX")]
    for slot, (tag, o) in zip(model.slots, mesh_children):
        if tag == "MESH":
            cls = "head" if segm[slot] and all(n in head for n in segm[slot]) else "body"
            for prmg in o.prmgs():
                for r in prmg.ranges:
                    out.append(Range(slot, "rigid", lods[slot], r.material, cls, None, None))
        elif tag == "SKIN":
            for weights, ys, ranges in _skin_prmgs(o):
                for mat, verts in ranges:
                    c = {"head": 0, "seam": 0, "body": 0}
                    for v in verts:
                        bones = {b for b, _ in weights[v]}
                        c["head" if bones & head else "seam" if bones <= seam else "body"] += 1
                    cls = "body" if c["body"] else "head" if c["head"] else "seam"
                    y = (min(ys[v] for v in verts), max(ys[v] for v in verts))
                    out.append(Range(slot, "skin", lods[slot], mat, cls, c, y))
        else:
            raise ValueError(f"mesh slot {slot}: unknown GEOM child {tag}")
    return out


def suggest(model):
    """(head-only material hashes, shared material hashes, [Range]); materials in MTRL order."""
    ranges = classify(model)
    by_mat = defaultdict(set)
    for r in ranges:
        by_mat[r.material].add(r.cls == "head")
    head_only = [model.materials[i].name for i in sorted(by_mat) if by_mat[i] == {True}]
    shared = [model.materials[i].name for i in sorted(by_mat) if by_mat[i] == {True, False}]
    return head_only, shared, ranges


def report(model, name):
    """The suggest command's text: the ranges, the shared materials, then the asset file
    (assets/models/<name>.toml)."""
    head_only, shared, ranges = suggest(model)
    lines = [f"# {name}: {len(model.nodes)} nodes, {len(model.materials)} materials. Draw ranges: "
             f"slot, kind, LOD mask, material, class, vertices head/seam/body, height (m):"]
    for r in ranges:
        counts = f"{r.counts['head']}/{r.counts['seam']}/{r.counts['body']}" if r.counts else "-"
        y = f"y {r.y[0]:.2f}-{r.y[1]:.2f}" if r.y else ""
        lines.append(f"#   slot {r.slot:2} {r.kind:5} lod {r.lod:#04x} {model.materials[r.material].name:08X} "
                     f"{r.cls:4} {counts:>14} {y}")
    for h in shared:
        lines.append(f"# SHARED {h:08X}: drawn by head and body ranges: a flag can't hide only the head "
                     f"(split the draws first); left out")
    lines.append(f"# assets/models/{name}.toml:")
    lines.append('kind = "model"')
    lines.append(f'inherits = "{name}"')
    if shared:
        lines.append("# left out, drawn by head and body ranges (split the draws first): "
                     + ", ".join(f"{h:08X}" for h in shared))
    lines.append("\n[materials]")
    hidden = MATERIAL_FLAG_NAMES["first_person_hidden"][1]
    for h in head_only:
        x = next(x for x in model.materials if x.name == h)
        flags = ", ".join(f'"{f}"' if isinstance(f, str) else f"{f:#x}" for f in material_flags_names(x.flags | hidden))
        lines.append(f'"{h:08X}".flags = [{flags}]')
    return "\n".join(lines)
