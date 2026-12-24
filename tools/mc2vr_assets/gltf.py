"""A minimal glTF 2.0 binary (.glb) reader: the triangle meshes of the default scene with their node
transforms applied, as plain lists. No third-party dependencies.

Reads POSITION, NORMAL, TEXCOORD_0, the indices and the material names; ignores everything else
(cameras, skins, animation, images). Positions and normals come out in glTF's own axes (+Y up);
the caller maps them to the engine's.
"""
import json
import math
import struct

COMPONENT = {5120: "b", 5121: "B", 5122: "h", 5123: "H", 5125: "I", 5126: "f"}
WIDTH = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4, "MAT4": 16}
MODE_TRIANGLES = 4


class Primitive:
    """One glTF primitive in world space: positions, normals, uvs (glTF's v-down convention, as
    D3D), triangles as index triples wound counter-clockwise seen from the front (glTF's rule)."""

    def __init__(self, mesh, material, positions, normals, uvs, triangles):
        self.mesh, self.material = mesh, material
        self.positions, self.normals, self.uvs, self.triangles = positions, normals, uvs, triangles


def _mat_mul(a, b):
    return [[sum(a[i][k] * b[k][j] for k in range(4)) for j in range(4)] for i in range(4)]


def _node_matrix(n):
    if "matrix" in n:
        m = n["matrix"]                       # column-major
        return [[m[c * 4 + r] for c in range(4)] for r in range(4)]
    tx, ty, tz = n.get("translation", (0, 0, 0))
    x, y, z, w = n.get("rotation", (0, 0, 0, 1))
    sx, sy, sz = n.get("scale", (1, 1, 1))
    r = [[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
         [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
         [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]]
    s = (sx, sy, sz)
    return [[r[i][0] * s[0], r[i][1] * s[1], r[i][2] * s[2], (tx, ty, tz)[i]] for i in range(3)] + [[0, 0, 0, 1]]


def _det3(m):
    return (m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1]) - m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0])
            + m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0]))


def _normal_matrix(m):
    """Inverse transpose of the upper 3x3 up to a positive factor: the cofactor matrix, negated for
    a mirroring transform (cofactors = det x inverse transpose). Normals are renormalized."""
    a = [row[:3] for row in m[:3]]
    c = [[a[(i + 1) % 3][(j + 1) % 3] * a[(i + 2) % 3][(j + 2) % 3]
             - a[(i + 1) % 3][(j + 2) % 3] * a[(i + 2) % 3][(j + 1) % 3] for j in range(3)] for i in range(3)]
    sign = -1.0 if _det3(m) < 0 else 1.0
    return [[sign * x for x in row] for row in c]


class Glb:
    def __init__(self, path):
        data = open(path, "rb").read()
        magic, version, length = struct.unpack_from("<4sII", data, 0)
        if magic != b"glTF" or version != 2:
            raise ValueError(f"{path}: not a glTF 2.0 binary")
        pos, self.json, self.bin = 12, None, b""
        while pos < length:
            size, kind = struct.unpack_from("<I4s", data, pos)
            chunk = data[pos + 8:pos + 8 + size]
            if kind == b"JSON":
                self.json = json.loads(chunk)
            elif kind == b"BIN\0":
                self.bin = chunk
            pos += 8 + size
        self.path = path

    def accessor(self, i):
        a = self.json["accessors"][i]
        if "sparse" in a:
            raise ValueError(f"{self.path}: sparse accessors are not supported")
        n, w, code = a["count"], WIDTH[a["type"]], COMPONENT[a["componentType"]]
        if "bufferView" not in a:
            return [tuple([0] * w)] * n
        bv = self.json["bufferViews"][a["bufferView"]]
        if bv.get("buffer", 0) != 0:
            raise ValueError(f"{self.path}: external buffers are not supported")
        base = bv.get("byteOffset", 0) + a.get("byteOffset", 0)
        elem = struct.calcsize("<" + code * w)
        stride = bv.get("byteStride", elem)
        vals = [struct.unpack_from("<" + code * w, self.bin, base + stride * k) for k in range(n)]
        if a.get("normalized"):
            lim = {"b": 127, "B": 255, "h": 32767, "H": 65535}[code]
            vals = [tuple(max(x / lim, -1.0) for x in v) for v in vals]
        return vals

    def primitives(self):
        """Every triangle primitive of the default scene's mesh nodes, in world space."""
        j = self.json
        scene = j["scenes"][j.get("scene", 0)]
        out = []

        def walk(ni, parent):
            node = j["nodes"][ni]
            m = _mat_mul(parent, _node_matrix(node))
            if "mesh" in node:
                out.extend(self._mesh(node["mesh"], m))
            for c in node.get("children", ()):
                walk(c, m)

        ident = [[float(i == k) for k in range(4)] for i in range(4)]
        for ni in scene.get("nodes", ()):
            walk(ni, ident)
        return out

    def _mesh(self, mi, m):
        j = self.json
        mesh = j["meshes"][mi]
        nm, flip = _normal_matrix(m), _det3(m) < 0
        prims = []
        for p in mesh["primitives"]:
            if p.get("mode", MODE_TRIANGLES) != MODE_TRIANGLES:
                raise ValueError(f"{self.path}: mesh {mesh.get('name')}: only triangle primitives are supported")
            at = p["attributes"]
            for need in ("POSITION", "NORMAL", "TEXCOORD_0"):
                if need not in at:
                    raise ValueError(f"{self.path}: mesh {mesh.get('name')}: no {need}")
            pos = [tuple(sum(m[r][c] * v[c] for c in range(3)) + m[r][3] for r in range(3))
                   for v in self.accessor(at["POSITION"])]
            nrm = []
            for v in self.accessor(at["NORMAL"]):
                t = [sum(nm[r][c] * v[c] for c in range(3)) for r in range(3)]
                l = math.sqrt(sum(x * x for x in t)) or 1.0
                nrm.append(tuple(x / l for x in t))
            uvs = [tuple(v) for v in self.accessor(at["TEXCOORD_0"])]
            idx = [v[0] for v in self.accessor(p["indices"])] if "indices" in p else list(range(len(pos)))
            tris = [tuple(idx[k:k + 3]) for k in range(0, len(idx) - 2, 3)]
            if flip:                              # a mirroring transform turns the winding over
                tris = [(a, c, b) for a, b, c in tris]
            mat = j["materials"][p["material"]].get("name", f"material{p['material']}") if "material" in p else None
            prims.append(Primitive(mesh.get("name", f"mesh{mi}"), mat, pos, nrm, uvs, tris))
        return prims
