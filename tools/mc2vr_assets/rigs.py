"""patch_rig assets: hardpoint records appended to stock models' node lists (HIER), the same records
on every model the patch names (docs/mod_assets.md "patch_rig"; the rules:
docs/reverse_engineering/model_hier.md "Rules for the toolset").

A record is placed in the model's axes (+X the character's left, +Y up, +Z forward for the player
models), relative to its parent node's rest pose: `offset` from the parent's rest origin and
`rotation` (XYZ Euler degrees, model axes). The stored local is parent-relative, so the record
follows the parent bone when it moves; across models with different rest poses it keeps the same
offset from its parent. Pure Python (row-vector 4x4 matrices: world = local x parent's world,
translation in row 3, as HIER stores them)."""
import math

from .formats import HierNode, hash_of

PATCH_RIG_FIELDS = {"kind", "id", "_file", "_dir", "models", "wad", "nodes"}
NODE_FIELDS = {"parent", "offset", "rotation"}


class RigError(ValueError):
    pass


def _mul(a, b):
    return [sum(a[4 * r + k] * b[4 * k + c] for k in range(4)) for r in range(4) for c in range(4)]


def _rigid_inverse(m):
    """Inverse of a rigid row-vector matrix (rotation rows 0-2, translation row 3)."""
    r = [[m[4 * i + j] for j in range(3)] for i in range(3)]
    t = m[12:15]
    rt = [[r[j][i] for j in range(3)] for i in range(3)]   # transpose
    ti = [-sum(t[k] * rt[k][j] for k in range(3)) for j in range(3)]
    return [rt[0][0], rt[0][1], rt[0][2], 0.0,
            rt[1][0], rt[1][1], rt[1][2], 0.0,
            rt[2][0], rt[2][1], rt[2][2], 0.0,
            ti[0], ti[1], ti[2], 1.0]


def _euler_xyz(deg):
    """Row-vector rotation: about X, then Y, then Z (model axes), degrees."""
    def rx(a):
        c, s = math.cos(a), math.sin(a)
        return [1, 0, 0, 0, 0, c, s, 0, 0, -s, c, 0, 0, 0, 0, 1]

    def ry(a):
        c, s = math.cos(a), math.sin(a)
        return [c, 0, -s, 0, 0, 1, 0, 0, s, 0, c, 0, 0, 0, 0, 1]

    def rz(a):
        c, s = math.cos(a), math.sin(a)
        return [c, s, 0, 0, -s, c, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1]
    x, y, z = (math.radians(float(v)) for v in deg)
    return _mul(_mul(rx(x), ry(y)), rz(z))


def rest_world(nodes):
    """Each node's model-space rest matrix from the HIER locals (parents precede children)."""
    out = []
    for n in nodes:
        local = list(n.local)
        out.append(local if n.parent < 0 else _mul(local, out[n.parent]))
    return out


def parse(a):
    """A patch_rig asset's [(record name, spec)], validated; `where` for messages is the file."""
    extra = set(a) - PATCH_RIG_FIELDS
    if extra:
        raise RigError(f"unknown field(s) {sorted(extra)} (patch_rig: models, wad, nodes)")
    models = a.get("models")
    if not models or not isinstance(models, list) or not all(isinstance(m, str) for m in models):
        raise RigError("`models`: a list of stock model names")
    if len(set(models)) != len(models):
        raise RigError("`models` names a model twice")
    nodes = a.get("nodes")
    if not nodes or not isinstance(nodes, dict):
        raise RigError("no [nodes.<name>] records")
    out = []
    for name, e in nodes.items():
        at = f"[nodes.{name}]"
        if not isinstance(e, dict) or set(e) - NODE_FIELDS or "parent" not in e:
            raise RigError(f"{at}: a table of parent (required), offset, rotation")
        for k in ("offset", "rotation"):
            v = e.get(k, [0.0, 0.0, 0.0])
            if not (isinstance(v, list) and len(v) == 3 and all(isinstance(x, (int, float)) for x in v)):
                raise RigError(f"{at}: `{k}` must be 3 numbers")
        out.append((name, e))
    return out


def append_records(model, records):
    """Appends each (name, spec) record to the Model's node list: flag 0, parent-relative local,
    inverse bind = inverse of its model-space rest, bbox +-0.01 (every stock record's), linked at
    the end of its parent's child chain; INFO node_count updated. Nothing else in the Model refers
    to the new index, and no existing index moves."""
    for name, spec in records:
        h = hash_of(name)
        if any(n.hash == h for n in model.nodes):
            raise RigError(f"record {name} ({h:08X}): the model already has a node of that hash")
        ph = hash_of(spec["parent"])
        parents = [i for i, n in enumerate(model.nodes) if n.hash == ph]
        if len(parents) != 1:
            raise RigError(f"record {name}: parent {spec['parent']} ({ph:08X}) found {len(parents)} times")
        p = parents[0]
        world = rest_world(model.nodes)
        pw = world[p]
        # Model-space rest of the record: the rotation in model axes, at the parent's rest origin
        # plus the offset (model axes).
        m = _euler_xyz(spec.get("rotation", [0, 0, 0]))
        off = [float(x) for x in spec.get("offset", [0, 0, 0])]
        m[12:15] = [pw[12] + off[0], pw[13] + off[1], pw[14] + off[2]]
        local = _mul(m, _rigid_inverse(pw))
        idx = len(model.nodes)
        node = HierNode(hash=h, flag=0, first_child=-1, parent=p, next_sibling=-1, pad=0,
                        local=local, inv_bind=_rigid_inverse(m),
                        bbox=[-0.01, -0.01, -0.01, 1.0, 0.01, 0.01, 0.01, 1.0])
        # Link at the end of the parent's child chain.
        parent = model.nodes[p]
        if parent.first_child < 0:
            parent.first_child = idx
        else:
            c = parent.first_child
            while model.nodes[c].next_sibling >= 0:
                c = model.nodes[c].next_sibling
            model.nodes[c].next_sibling = idx
        model.nodes.append(node)
        if idx >= 0x7FFF:
            raise RigError("node list full")
    model.info.node_count = len(model.nodes)
