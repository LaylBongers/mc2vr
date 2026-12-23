#!/usr/bin/env python3
"""Build the mod's own wad, `mc2vr.wad`: new rigid models in the engine's own formats.

Usage:
  mc2vr_wad.py build [-o build/data/mc2vr.wad]      write the wad (no game data needed)
  mc2vr_wad.py roundtrip <wad> <block-regex>        parse every Model in the matching blocks and
                                                    re-serialize it through the data model; byte compare
  mc2vr_wad.py verify <wad>                         read a wad back (ours or stock): header, INDX,
                                                    ASET, blocks, every UCFX CSUM, and our models' geometry
  mc2vr_wad.py list                                 the models this tool builds, with their name hashes

Formats: docs/reverse_engineering/asset_pipeline.md, wad_format.md, tdb_format.md (UCFX).
What it builds and why: docs/mod_assets.md.

Steering wheel axes (model space, metres): centre at the origin, the wheel plane is XY, the column
axis is +Z and points toward the driver; +Y is the wheel's 12 o'clock. Spokes at 3, 6 and 9 o'clock.
The hub sits on the column side (-Z, dished away from the driver).
"""
import argparse
import math
import re
import struct
import sys
import zlib
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from tdb_dump import name_hash  # noqa: E402  (the engine's Lti_LazyNameHash)

SECTOR = 0x8000
TYPE_MODEL = name_hash(b"Model")       # 5B724250
TYPE_TEXTURE = name_hash(b"texture")   # F011157A
ASSET_CLASS_MODEL = 19                 # ASET type class of a Model (vz.wad: 3007 entries)


def ucfx_csum(b):
    """UCFX trailer checksum: CRC-32 (reflected 0xEDB88320) with init 0 and no final xor,
    over the file up to the "CSUM" tag. Matches every Model and Texture checked in vz.wad."""
    return zlib.crc32(b, 0xFFFFFFFF) ^ 0xFFFFFFFF


# ---------------------------------------------------------------------------------------------
# UCFX chunk trees
# ---------------------------------------------------------------------------------------------

class Chunk:
    """A UCFX entry: a leaf with data, or a group with kids (offset -1, size 0 on disk)."""
    __slots__ = ("tag", "data", "kids")

    def __init__(self, tag, data=None, kids=None):
        self.tag, self.data, self.kids = tag, data, kids

    def kid(self, tag):
        return next(k for k in self.kids if k.tag == tag)

    def __repr__(self):
        return f"Chunk({self.tag!r}, {len(self.data)} B)" if self.kids is None else \
            f"Chunk({self.tag!r}, [{', '.join(k.tag for k in self.kids)}])"


def ucfx_read(f, check=True):
    """Header {"UCFX", data base, 0, 0, entry count}, 20-byte entries {tag, offset from the base,
    size, siblings left, descendant count}, the data, then {"CSUM", crc}. Returns the root list."""
    assert f[:4] == b"UCFX", f[:4]
    base, z0, z1, n = struct.unpack_from("<4I", f, 4)
    assert (z0, z1) == (0, 0) and base == 0x14 + 20 * n
    ents = [struct.unpack_from("<4sIIII", f, 0x14 + 20 * i) for i in range(n)]

    def parse(i):
        tag, off, size, left, desc = ents[i]
        if off == 0xFFFFFFFF:
            assert size == 0
            kids, j, end = [], i + 1, i + 1 + desc
            while j < end:
                j, k = parse(j)
                kids.append(k)
            assert j == end
            return j, Chunk(tag.decode("latin-1"), kids=kids)
        assert desc == 0
        return i + 1, Chunk(tag.decode("latin-1"), data=f[base + off:base + off + size])

    def check_left(lo, hi):
        i, idx = lo, []
        while i < hi:
            idx.append(i)
            i += 1 + ents[i][4]
        for r, k in enumerate(idx):
            assert ents[k][3] == len(idx) - 1 - r, ("siblings left", k)
            if ents[k][1] == 0xFFFFFFFF:
                check_left(k + 1, k + 1 + ents[k][4])

    check_left(0, n)
    roots, i = [], 0
    while i < n:
        i, c = parse(i)
        roots.append(c)
    end = base + sum(e[2] for e in ents if e[1] != 0xFFFFFFFF)
    if check:
        assert f[end:end + 4] == b"CSUM" and len(f) == end + 8, "no CSUM trailer"
        assert struct.unpack_from("<I", f, end + 4)[0] == ucfx_csum(f[:end]), "CSUM mismatch"
    return roots


def ucfx_write(roots):
    """Inverse of ucfx_read: entries depth-first, leaf data back to back in entry order
    (no alignment, as the stock files), then the CSUM trailer."""
    ents, data = [], bytearray()

    def emit(chunks):
        for r, c in enumerate(chunks):
            left = len(chunks) - 1 - r
            if c.kids is None:
                ents.append([c.tag, len(data), len(c.data), left, 0])
                data.extend(c.data)
            else:
                k = len(ents)
                ents.append([c.tag, 0xFFFFFFFF, 0, left, 0])
                emit(c.kids)
                ents[k][4] = len(ents) - k - 1

    emit(roots)
    out = bytearray(b"UCFX" + struct.pack("<4I", 0x14 + 20 * len(ents), 0, 0, len(ents)))
    for tag, off, size, left, desc in ents:
        out += struct.pack("<4sIIII", tag.encode("latin-1"), off, size, left, desc)
    out += data
    out += b"CSUM" + struct.pack("<I", ucfx_csum(out))
    return bytes(out)


# ---------------------------------------------------------------------------------------------
# The Model data model (ModelResource_Load and its chunk readers)
# ---------------------------------------------------------------------------------------------

class Struct:
    """A fixed binary record: FIELDS = [(name, struct code)], little-endian."""
    FIELDS = ()

    def __init__(self, **kw):
        for name, _ in self.FIELDS:
            setattr(self, name, kw.get(name))

    @classmethod
    def fmt(cls):
        return "<" + "".join(c for _, c in cls.FIELDS)

    @classmethod
    def size(cls):
        return struct.calcsize(cls.fmt())

    @classmethod
    def unpack(cls, b, off=0):
        vals, it, o = struct.unpack_from(cls.fmt(), b, off), 0, cls()
        for name, code in cls.FIELDS:
            n = struct.calcsize("<" + code) // struct.calcsize("<" + code.lstrip("0123456789"))
            v = vals[it:it + n]
            setattr(o, name, list(v) if code[0].isdigit() else v[0])
            it += n
        return o

    def pack(self):
        vals = []
        for name, code in self.FIELDS:
            v = getattr(self, name)
            vals.extend(v if code[0].isdigit() else [v])
        return struct.pack(self.fmt(), *vals)


class ModelInfo(Struct):
    """Model INFO, 0x48 bytes (Model_ReadInfoChunk)."""
    FIELDS = [("version", "I"),        # 0x39 in every model seen
              ("bbox", "6f"),          # min xyz, max xyz
              ("flags", "I"),          # 0x290 props/cells, 0x90 vehicles, 0xb0 boats
              ("node_count", "I"), ("material_count", "I"), ("segm_count", "I"),
              ("slot_count", "I"), ("u30", "I"), ("lod_set_count", "I"),
              ("f38", "f"), ("f3c", "f"),  # 30.0 / 5.0 props, 20.0 / 5.0 vehicles
              ("u40", "I"), ("lod_masks", "4B")]  # props with one LOD set: 0 / (0, 0, 1, 0)


class HierNode(Struct):
    """HIER entry, 0xb0 bytes (Model_ReadHierChunk)."""
    FIELDS = [("hash", "I"), ("flag", "h"), ("first_child", "h"), ("parent", "h"),
              ("next_sibling", "h"), ("pad", "I"), ("local", "16f"), ("inv_bind", "16f"),
              ("bbox", "8f")]  # min xyz 1, max xyz 1


class Segm(Struct):
    FIELDS = [("node", "H"), ("slot", "B"), ("lod_mask", "B")]


class Material:
    """One serialized PgMaterial (PgMaterial_Read); variable length (texture count)."""

    def __init__(self, b=None, off=0):
        if b is None:
            return
        p = off
        self.name, = struct.unpack_from("<I", b, p); p += 4
        self.colours = list(struct.unpack_from("<12f", b, p)); p += 48
        self.scalars = list(struct.unpack_from("<4I", b, p)); p += 16   # raw: floats and words mixed
        self.v40 = list(struct.unpack_from("<4f", b, p)); p += 16
        self.uv = list(struct.unpack_from("<5f", b, p)); p += 20
        self.flags, n = struct.unpack_from("<HH", b, p); p += 4
        self.textures = list(struct.unpack_from("<%dI" % n, b, p)); p += 4 * n
        self.shader, self.surface = struct.unpack_from("<II", b, p); p += 8
        self.end = p

    def pack(self):
        return (struct.pack("<I", self.name) + struct.pack("<12f", *self.colours)
                + struct.pack("<4I", *self.scalars) + struct.pack("<4f", *self.v40)
                + struct.pack("<5f", *self.uv) + struct.pack("<HH", self.flags, len(self.textures))
                + struct.pack("<%dI" % len(self.textures), *self.textures)
                + struct.pack("<II", self.shader, self.surface))


class PrmgInfo(Struct):
    """PRMG INFO, 0x3c bytes (MeshSubmesh_LoadPrmg)."""
    FIELDS = [("range_count", "I"), ("merged_count", "I"), ("blend_shape_count", "I"),
              ("vs_key0", "I"), ("vs_key1", "I"),   # vertex-shader keys (table 0x0197ca40)
              ("sphere", "4f"), ("bbox", "6f")]


class PrimRange(Struct):
    """PRMT entry, 0x10 bytes: one DrawIndexedPrimitive (triangle strip)."""
    FIELDS = [("material", "I"), ("start_index", "I"), ("prim_count", "H"),
              ("min_index", "H"), ("max_index", "H"), ("vertex_count", "H")]


class Stream:
    """STRM {info {element count incl. END, stride, vertex count}, decl (D3DVERTEXELEMENT9s), data}."""

    def __init__(self, c=None):
        if c is None:
            return
        self.kid_tags = [k.tag for k in c.kids]
        self.n_elems, self.stride, self.count = struct.unpack("<3I", c.kid("info").data)
        decl = c.kid("decl").data
        self.decl = [struct.unpack_from("<HHBBBB", decl, 8 * i) for i in range(len(decl) // 8)]
        self.data = c.kid("data").data
        assert len(self.data) == self.stride * self.count and len(self.decl) == self.n_elems

    def chunk(self):
        parts = {"info": struct.pack("<3I", self.n_elems, self.stride, self.count),
                 "decl": b"".join(struct.pack("<HHBBBB", *e) for e in self.decl),
                 "data": self.data}
        return Chunk("STRM", kids=[Chunk(t, parts[t]) for t in self.kid_tags])


class Prmg:
    """A rigid sub-mesh: INFO, STRM, AREA, IBUF, PRMT (+ blend-shape chunks kept raw)."""

    def __init__(self, c=None):
        self.items = []  # ordered (tag, object)
        if c is None:
            return
        for k in c.kids:
            if k.tag == "INFO":
                self.info = PrmgInfo.unpack(k.data)
                assert len(k.data) == PrmgInfo.size()
                self.items.append(("INFO", self.info))
            elif k.tag == "STRM":
                self.stream = Stream(k)
                self.items.append(("STRM", self.stream))
            elif k.tag in ("AREA", "IBUF"):
                n, = struct.unpack("<I", k.kid("info").data)
                data = k.kid("data").data
                # AREA: n strip triangles, a half-float area each; IBUF: n u16 indices
                assert [x.tag for x in k.kids] == ["info", "data"] and len(data) == 2 * n
                setattr(self, k.tag.lower(), (n, data))
                self.items.append((k.tag, (n, data)))
            elif k.tag == "PRMT":
                i = self.info
                assert len(k.data) == 16 * (i.range_count + i.merged_count)
                self.ranges = [PrimRange.unpack(k.data, 16 * j) for j in range(i.range_count)]
                self.merged = [PrimRange.unpack(k.data, 16 * (i.range_count + j)) for j in range(i.merged_count)]
                self.items.append(("PRMT", None))
            else:
                self.items.append((k.tag, k))

    def chunk(self):
        kids = []
        for tag, o in self.items:
            if tag == "INFO":
                kids.append(Chunk("INFO", self.info.pack()))
            elif tag == "STRM":
                kids.append(self.stream.chunk())
            elif tag in ("AREA", "IBUF"):
                n, data = getattr(self, tag.lower())
                kids.append(Chunk(tag, kids=[Chunk("info", struct.pack("<I", n)), Chunk("data", data)]))
            elif tag == "PRMT":
                kids.append(Chunk("PRMT", b"".join(r.pack() for r in self.ranges + self.merged)))
            else:
                kids.append(o)
        return Chunk("PRMG", kids=kids)


class Mesh:
    """MESH {INFO (sub-mesh count), PRMG...}; other children kept raw."""

    def __init__(self, c=None):
        self.items = []
        if c is None:
            return
        for k in c.kids:
            if k.tag == "INFO":
                self.items.append(("INFO", None))
            elif k.tag == "PRMG":
                self.items.append(("PRMG", Prmg(k)))
            else:
                self.items.append((k.tag, k))
        n, = struct.unpack("<I", c.kid("INFO").data)
        assert n == len(self.prmgs())

    def prmgs(self):
        return [o for t, o in self.items if t == "PRMG"]

    def chunk(self):
        kids = []
        for tag, o in self.items:
            if tag == "INFO":
                kids.append(Chunk("INFO", struct.pack("<I", len(self.prmgs()))))
            elif tag == "PRMG":
                kids.append(o.chunk())
            else:
                kids.append(o)
        return Chunk("MESH", kids=kids)


class Model:
    """A Model file: the chunks ModelResource_Load reads, typed; unknown chunks (PHY2, STAM, BSHP,
    MIXR, SKIN/TINY meshes) kept raw in their place."""

    def __init__(self, data=None):
        self.items = []
        if data is None:
            return
        for c in ucfx_read(data):
            t = c.tag
            if t == "INFO":
                assert len(c.data) == ModelInfo.size()
                self.info = ModelInfo.unpack(c.data)
                self.items.append((t, None))
            elif t == "HIER":
                assert len(c.data) % HierNode.size() == 0
                self.nodes = [HierNode.unpack(c.data, o) for o in range(0, len(c.data), HierNode.size())]
                self.items.append((t, None))
            elif t == "MTRL":
                self.materials, p = [], 0
                while p < len(c.data):
                    m = Material(c.data, p)
                    self.materials.append(m)
                    p = m.end
                self.items.append((t, None))
            elif t == "SEGM":
                self.segm = [Segm.unpack(c.data, o) for o in range(0, len(c.data), 4)]
                self.items.append((t, None))
            elif t == "GEOM":
                self.geom_items = []
                for k in c.kids:
                    if k.tag == "INDX":
                        self.slots = list(struct.unpack("<%dH" % (len(k.data) // 2), k.data))
                        self.geom_items.append(("INDX", None))
                    elif k.tag == "INFO":
                        self.geom_items.append(("INFO", None))
                    elif k.tag == "MESH":
                        self.geom_items.append(("MESH", Mesh(k)))
                    else:
                        self.geom_items.append((k.tag, k))
                self.items.append((t, None))
            else:
                self.items.append((t, c))

    def meshes(self):
        return [o for t, o in self.geom_items if t in ("MESH",)]

    def chunks(self):
        out = []
        for t, o in self.items:
            if t == "INFO":
                out.append(Chunk(t, self.info.pack()))
            elif t == "HIER":
                out.append(Chunk(t, b"".join(n.pack() for n in self.nodes)))
            elif t == "MTRL":
                out.append(Chunk(t, b"".join(m.pack() for m in self.materials)))
            elif t == "SEGM":
                out.append(Chunk(t, b"".join(s.pack() for s in self.segm)))
            elif t == "GEOM":
                kids = []
                n_mesh = sum(1 for gt, _ in self.geom_items if gt not in ("INFO", "INDX"))
                for gt, go in self.geom_items:
                    if gt == "INFO":
                        kids.append(Chunk("INFO", struct.pack("<I", n_mesh)))
                    elif gt == "INDX":
                        kids.append(Chunk("INDX", struct.pack("<%dH" % len(self.slots), *self.slots)))
                    elif gt == "MESH":
                        kids.append(go.chunk())
                    else:
                        kids.append(go)
                out.append(Chunk("GEOM", kids=kids))
            else:
                out.append(o)
        return out

    def serialize(self):
        return ucfx_write(self.chunks())


# ---------------------------------------------------------------------------------------------
# Blocks and the wad container
# ---------------------------------------------------------------------------------------------

def block_pack_files(files):
    """Unpacked block: u32 count, {name hash, type hash, 0, size} per file, the files unaligned."""
    out = bytearray(struct.pack("<I", len(files)))
    for nh, th, f in files:
        out += struct.pack("<4I", nh, th, 0, len(f))
    for _, _, f in files:
        out += f
    return bytes(out)


def block_files(data):
    n, = struct.unpack_from("<I", data, 0)
    pos = 4 + 16 * n
    for k in range(n):
        nh, th, z, size = struct.unpack_from("<4I", data, 4 + 16 * k)   # z: 0, except in P001+ blocks
        yield nh, th, data[pos:pos + size]
        pos += size
    assert pos == len(data)


def sges_pack(data):
    """One "segs" stream (byte order "sges"): {u16 4, u16 n, u32 unpacked, u32 packed (16-aligned
    end)}, then n x {u16 packed (0 = 0x10000), u16 unpacked (0 = 0x10000), u32 offset | 1 = deflated},
    then the raw-deflate segments of 64 KB each, each starting 16-aligned. Padded to whole sectors."""
    segs = [data[i:i + 0x10000] for i in range(0, len(data), 0x10000)] or [b""]
    hdr_end = 16 + 8 * len(segs)
    pos = (hdr_end + 15) & ~15
    table, body = bytearray(), bytearray(pos - hdr_end)
    for s in segs:
        c = zlib.compressobj(9, zlib.DEFLATED, -15)
        z = c.compress(s) + c.flush()
        if len(z) < len(s) and len(z) < 0x10000:
            payload, off = z, pos | 1
        else:
            payload, off = s, pos
        table += struct.pack("<HHI", len(payload) & 0xFFFF, len(s) & 0xFFFF, off)
        body += payload
        pad = -len(payload) % 16
        body += bytes(pad)
        pos += len(payload) + pad
    out = b"sges" + struct.pack("<HHII", 4, len(segs), len(data), pos) + table + body
    assert len(out) == pos
    return out + bytes(-len(out) % SECTOR)


# The per-type-class salt table (36 u32) at 0x48: ASET lookups key on name hash ^ salt[class]
# (FUN_00875420). Identical in vz.wad, shell.wad and Loading.wad; the DATA entry's count (36) is its size.
TYPE_SALTS = bytes.fromhex(
    "a8d846fa28870e149ad33171e2540a8ff8ab0a3b3ef15e66d0f653f778e9e5395a5422c1541ab8e6874ddfe8c7597320"
    "4e900b60143c27e5612d98dece7ae799556516185dc34756bc8d0bfa5042725b862f613410ca8b9f5c81021620830efe"
    "f247ceacc4307d4dd52948ea7a1511f01463febc5abd08567f8010636adfb9590793567c7103e7ecbb49f61c80864942")
# The 258-byte marker after PTHS in vz.wad and shell.wad (= data/vz.bin); unread by the engine.
PTHS_TRAILER = (
    b"xa37dd45ffe100bfffcc9753aabac325f07cb3fa231144fe2e33ae4783feead2b8a73ff021fac326df0ef9753ab9c"
    b"df6573ddff0312fab0b0ff39779eaff312a4f5de65892ffee33a44569bebf21f66d22e54a22347efd375981188743af"
    b"d99baacc342d88a99321235798725fedcbf43252669dade32415fee89da543bf23d4ex")
HEADER_AREA = 0x208000   # stock: INDX/ASET/PTHS area; the engine reads DATA.offset bytes of header


def wad_write(blocks, assets):
    """blocks: [(path, P index, [(name hash, type hash, bytes)])] in INDX order.
    assets: [(name hash, (q0, q1, q2, q3) block indices or 0xFFFF, type class)].
    Layout as the stock wads: header page {FFCS, 2, 7, INDX, DATA, CSUM, ASET, PTHS, salts}, at 0x8000
    INDX, ASET, PTHS (+ marker), blocks from 0x208000 on sector boundaries."""
    indx, data, max_files = [], bytearray(), 0
    sector = HEADER_AREA // SECTOR
    for path, p_index, files in blocks:
        unpacked = block_pack_files(files)
        raw = sges_pack(unpacked)
        n_sect = len(raw) // SECTOR
        # bits 16-30: resident size in 4 KB pages, ceil per Model/texture file (other types count 0;
        # Loading.wad's textures count their pixel data only: not needed here)
        pages = sum(-(-len(f) // 4096) for _, th, f in files if th == TYPE_MODEL)
        assert n_sect < 0x10000 and pages < 0x8000
        indx.append((sector, (p_index << 24) | -(-len(unpacked) // SECTOR), 0x80000000 | (pages << 16) | n_sect))
        data += raw
        sector += n_sect
        max_files = max(max_files, len(files))
    meta = bytearray()
    off_indx = SECTOR
    meta += b"".join(struct.pack("<3I", *e) for e in indx)
    off_aset = SECTOR + len(meta)
    meta += b"".join(struct.pack("<I4HI", h, *q, cls) for h, q, cls in assets)
    off_pths = SECTOR + len(meta)
    meta += b"".join(p.encode("latin-1") + b"\0" for p, _, _ in blocks)
    meta += PTHS_TRAILER + b"\0"
    assert SECTOR + len(meta) <= HEADER_AREA
    # CSUM: {u32 value, u32 count}. count = the most files in one block (sizes the registration table,
    # FUN_00872e70; matches Loading 3, shell 416). value: unknown semantics (vtable +0x44 getter, no
    # caller found); ours = CRC-32 (UCFX variant) of INDX+ASET+PTHS, a content fingerprint.
    csum_value = ucfx_csum(bytes(meta))
    hdr = b"FFCS" + struct.pack("<II", 2, 7)
    hdr += struct.pack("<4sII", b"INDX", off_indx, len(indx))
    hdr += struct.pack("<4sII", b"DATA", HEADER_AREA, len(TYPE_SALTS) // 4)
    hdr += struct.pack("<4sII", b"CSUM", csum_value, max_files)
    hdr += struct.pack("<4sII", b"ASET", off_aset, len(assets))
    hdr += struct.pack("<4sII", b"PTHS", off_pths, len(blocks))
    hdr += TYPE_SALTS
    out = bytearray(HEADER_AREA)
    out[:len(hdr)] = hdr
    out[SECTOR:SECTOR + len(meta)] = meta
    return bytes(out) + bytes(data)


class WadReader:
    """Minimal reader for verification (tools/wad_extract.py is the reference reader)."""

    def __init__(self, path):
        self.f = open(path, "rb")
        h = self.f.read(0x48 + 0x90)
        magic, ver, seven = struct.unpack_from("<4sII", h, 0)
        assert magic == b"FFCS" and ver == 2 and seven == 7
        self.chunks = {}
        for i in range(5):
            tag, a, b = struct.unpack_from("<4sII", h, 12 + 12 * i)
            self.chunks[tag.decode()] = (a, b)
        assert list(self.chunks) == ["INDX", "DATA", "CSUM", "ASET", "PTHS"]
        self.salts = h[0x48:0x48 + 4 * self.chunks["DATA"][1]]
        off, n = self.chunks["INDX"]
        self.f.seek(off)
        self.index = [struct.unpack("<3I", self.f.read(12)) for _ in range(n)]
        off, n = self.chunks["ASET"]
        self.f.seek(off)
        self.assets = [struct.unpack("<I4HI", self.f.read(16)) for _ in range(n)]
        off, n = self.chunks["PTHS"]
        self.f.seek(off)
        raw = self.f.read(min(n * 260 + 300, self.chunks["DATA"][0] - off))
        parts = raw.split(b"\0")
        self.paths = [p.decode("latin-1") for p in parts[:n]]
        self.trailer = parts[n]

    def block(self, i):
        w0, w1, w2 = self.index[i]
        self.f.seek((w0 & 0x3FFFF) * SECTOR)
        raw = self.f.read((w2 & 0xFFFF) * SECTOR)
        assert raw[:4] == b"sges"
        ver, n, full, total = struct.unpack_from("<HHII", raw, 4)
        out = bytearray()
        for s in range(n):
            zs, us, off = struct.unpack_from("<HHI", raw, 16 + 8 * s)
            zs, us = zs or 0x10000, us or 0x10000
            seg = raw[off & ~1:(off & ~1) + zs]
            out += zlib.decompress(seg, -15) if off & 1 else seg
        assert len(out) == full and total <= len(raw)
        return bytes(out)


# ---------------------------------------------------------------------------------------------
# The steering wheel family
# ---------------------------------------------------------------------------------------------

# Stock material CFC6F101 of civ_veh_car_w8 (Model 9C318A56, MTRL entry 3): PgDiffFP (343AF931), one
# texture 54255BDB = "global_veh_civilian_interior" (vz.wad c39999_P000_Q3, 512x512 DXT1), surface
# None (4FF9F863), flags 0x80. The W8's own steering wheel rim is drawn with it (UV ~0.87-0.95,
# 0.06-0.14: a uniform dark grey, ~62/255). Serialized bytes copied verbatim.
WHEEL_MATERIAL = bytes.fromhex(
    "01f1c6cf0000803f0000803f0000803f0000000000000000000000000000803f0000803f0000803f0000000000000000"
    "000000000000803f0000803f0000803f0000803f0000000000000000000000000000000000000000000000000000803f"
    "0000803f0000000080000100db5b255431f93a3463f8f94f")
# Vertex layout and shader keys of the W8's PgDiffFP sub-meshes (18 ranges): stride 20,
# position FLOAT16_4 (w 1), texcoord FLOAT16_2, normal FLOAT16_4 (w 1); no tangent (no normal map).
DECL_PNT20 = [(0, 0, 16, 0, 0, 0), (0, 8, 15, 0, 5, 0), (0, 12, 16, 0, 3, 0), (255, 0, 17, 0, 0, 0)]
VS_KEYS_PNT20 = (0x35957B11, 0xA9EA4CF7)
UV_PATCH = (0.875, 0.935, 0.075, 0.125)   # u0 u1 v0 v1 inside the W8 rim's texture region

WHEEL_RADII_CM = range(14, 27)            # rim radius (centre of the tube), 1 cm steps
RIM_TUBE = 0.016
RIM_SEGS, TUBE_SEGS = 36, 8
SPOKE_W, SPOKE_T = 0.028, 0.010           # spoke width (in the wheel plane) and thickness
HUB_R, HUB_Z0, HUB_Z1, HUB_SEGS = 0.042, -0.040, -0.010, 16
SPOKE_ANGLES = (0.0, 180.0, 270.0)        # degrees from +X about +Z: 3, 9 and 6 o'clock


def wheel_name(r_cm):
    return f"mc2vr_steering_wheel_r{r_cm}"


def _norm(v):
    l = math.sqrt(sum(x * x for x in v))
    return [x / l for x in v]


def _cross(a, b):
    return [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]]


def _sub(a, b):
    return [a[i] - b[i] for i in range(3)]


class MeshBuilder:
    """Vertices (pos, uv, normal) and triangle strips joined with degenerates. Winding: as the stock
    strips, for an even strip triangle (a, b, c) cross(b - a, c - a) points along the outward normal."""

    def __init__(self):
        self.verts, self.strips = [], []

    def vert(self, p, n, uv):
        self.verts.append((list(p), list(uv), _norm(n)))
        return len(self.verts) - 1

    def strip(self, s):
        """Add a strip, oriented: if its first triangle's winding (strip parity applied) disagrees
        with the vertex normals, a leading duplicate shifts the parity of the whole strip."""
        P = [self.verts[k][0] for k in s[:3]]
        cr = _cross(_sub(P[1], P[0]), _sub(P[2], P[0]))
        n = [sum(self.verts[k][2][j] for k in s[:3]) for j in range(3)]
        self.strips.append(s if sum(cr[j] * n[j] for j in range(3)) > 0 else [s[0]] + s)

    def grid(self, rows):
        """rows: equal-length vertex-index lists; one strip per pair of neighbouring rows."""
        for j in range(len(rows) - 1):
            s = []
            for a, b in zip(rows[j], rows[j + 1]):
                s += [b, a]
            self.strip(s)

    def cap(self, ring):
        """A convex polygon (ring without the closing duplicate) as one zig-zag strip."""
        s, lo, hi = [ring[0]], 1, len(ring) - 1
        while lo <= hi:
            s.append(ring[lo])
            if lo != hi:
                s.append(ring[hi])
            lo, hi = lo + 1, hi - 1
        self.strip(s)

    def indices(self):
        out = []
        for s in self.strips:
            if out:
                if len(out) % 2:      # keep the next strip on an even position
                    out.append(out[-1])
                out += [out[-1], s[0]]
            out += s
        return out


def build_wheel_geometry(R):
    mb = MeshBuilder()
    u0, u1, v0, v1 = UV_PATCH
    # rim: torus around +Z; phi around the wheel, theta around the tube
    rows = []
    for j in range(TUBE_SEGS + 1):
        th = 2 * math.pi * j / TUBE_SEGS
        row = []
        for i in range(RIM_SEGS + 1):
            ph = 2 * math.pi * i / RIM_SEGS
            c, s = math.cos(ph), math.sin(ph)
            n = [math.cos(th) * c, math.cos(th) * s, math.sin(th)]
            p = [(R + RIM_TUBE * math.cos(th)) * c, (R + RIM_TUBE * math.cos(th)) * s, RIM_TUBE * math.sin(th)]
            row.append(mb.vert(p, n, (u0 + (u1 - u0) * i / RIM_SEGS, v0 + (v1 - v0) * j / TUBE_SEGS)))
        rows.append(row)
    mb.grid(rows)
    # spokes: flat bars from the hub rim to the inside of the rim tube, dished toward -Z at the hub
    for ang in SPOKE_ANGLES:
        a = math.radians(ang)
        d = [math.cos(a), math.sin(a), 0.0]          # along the spoke
        w = [-math.sin(a), math.cos(a), 0.0]         # across, in the wheel plane
        z_in, z_out = (HUB_Z0 + HUB_Z1) / 2, 0.0
        r_in, r_out = HUB_R * 0.8, R - RIM_TUBE * 0.5
        axis = _norm([d[0] * (r_out - r_in), d[1] * (r_out - r_in), z_out - z_in])
        up = _norm(_cross(axis, w))                  # spoke face normal, toward +Z (driver side)
        faces = [((+1, +1), (+1, -1), w), ((-1, +1), (+1, +1), up),
                 ((-1, -1), (-1, +1), [-x for x in w]), ((+1, -1), (-1, -1), [-x for x in up])]
        for ca, cb, n in faces:
            row_in, row_out = [], []
            for sa, su in (ca, cb):
                off = [sa * SPOKE_W / 2 * w[k] + su * SPOKE_T / 2 * up[k] for k in range(3)]
                pin = [d[0] * r_in + off[0], d[1] * r_in + off[1], z_in + off[2]]
                pout = [d[0] * r_out + off[0], d[1] * r_out + off[1], z_out + off[2]]
                row_in.append(mb.vert(pin, n, (u0, v0)))
                row_out.append(mb.vert(pout, n, (u1, v1)))
            mb.grid([row_in, row_out])
    # hub: a cylinder from HUB_Z0 to HUB_Z1 with both caps
    side_lo, side_hi, cap_lo, cap_hi = [], [], [], []
    for i in range(HUB_SEGS + 1):
        a = 2 * math.pi * i / HUB_SEGS
        c, s = math.cos(a), math.sin(a)
        uv = (u0 + (u1 - u0) * i / HUB_SEGS, v0)
        side_lo.append(mb.vert((HUB_R * c, HUB_R * s, HUB_Z0), (c, s, 0), uv))
        side_hi.append(mb.vert((HUB_R * c, HUB_R * s, HUB_Z1), (c, s, 0), (uv[0], v1)))
    for i in range(HUB_SEGS):
        a = 2 * math.pi * i / HUB_SEGS
        c, s = math.cos(a), math.sin(a)
        uv = (u0 + (u1 - u0) * (0.5 + 0.5 * c), v0 + (v1 - v0) * (0.5 + 0.5 * s))
        cap_lo.append(mb.vert((HUB_R * c, HUB_R * s, HUB_Z0), (0, 0, -1), uv))
        cap_hi.append(mb.vert((HUB_R * c, HUB_R * s, HUB_Z1), (0, 0, 1), uv))
    mb.grid([side_lo, side_hi])
    mb.cap(cap_hi)
    mb.cap(cap_lo)
    return mb


def _half(x):
    return struct.unpack("<e", struct.pack("<e", x))[0]


def build_wheel_model(r_cm):
    """A Model laid out as the stock one-node props without collision (vz.wad c30001 E55C541A,
    resident2 58B3F137: INFO, HIER, MTRL, SEGM, GEOM{INFO, INDX, MESH{INFO, PRMG{INFO, STRM, AREA,
    IBUF, PRMT}}}), with the one-LOD-set INFO values of resident2's single-node props (17893A0B)."""
    R = r_cm / 100.0
    name = wheel_name(r_cm)
    h = name_hash(name.encode())
    mb = build_wheel_geometry(R)
    idx = mb.indices()
    assert len(mb.verts) < 0x10000
    vdata = bytearray()
    for p, uv, n in mb.verts:
        vdata += struct.pack("<4e2e4e", p[0], p[1], p[2], 1.0, uv[0], uv[1], n[0], n[1], n[2], 1.0)
    mn = [min(v[0][k] for v in mb.verts) for k in range(3)]
    mx = [max(v[0][k] for v in mb.verts) for k in range(3)]
    centre = [(mn[k] + mx[k]) / 2 for k in range(3)]
    radius = math.dist(mn, mx) / 2
    # AREA: one half-float per strip triangle, its area (0 for the degenerates)
    hp = [[_half(x) for x in v[0]] for v in mb.verts]
    areas = []
    for t in range(len(idx) - 2):
        a, b, c = idx[t:t + 3]
        cr = _cross(_sub(hp[b], hp[a]), _sub(hp[c], hp[a]))
        areas.append(0.0 if len({a, b, c}) < 3 else 0.5 * math.sqrt(sum(x * x for x in cr)))
    prims = len(idx) - 2
    rng = PrimRange(material=0, start_index=0, prim_count=prims, min_index=0,
                    max_index=len(mb.verts) - 1, vertex_count=len(mb.verts))
    pg = Prmg()
    pg.info = PrmgInfo(range_count=1, merged_count=1, blend_shape_count=0,
                       vs_key0=VS_KEYS_PNT20[0], vs_key1=VS_KEYS_PNT20[1],
                       sphere=centre + [radius], bbox=mn + mx)
    st = Stream()
    st.kid_tags, st.n_elems, st.stride, st.count = ["info", "decl", "data"], len(DECL_PNT20), 20, len(mb.verts)
    st.decl, st.data = DECL_PNT20, bytes(vdata)
    pg.stream = st
    pg.area = (prims, struct.pack("<%de" % prims, *areas))
    pg.ibuf = (len(idx), struct.pack("<%dH" % len(idx), *idx))
    pg.ranges, pg.merged = [rng], [PrimRange.unpack(rng.pack())]   # one range: merged = a copy
    pg.items = [("INFO", None), ("STRM", None), ("AREA", None), ("IBUF", None), ("PRMT", None)]
    mesh = Mesh()
    mesh.items = [("INFO", None), ("PRMG", pg)]
    m = Model()
    m.info = ModelInfo(version=0x39, bbox=mn + mx, flags=0x290, node_count=1, material_count=1,
                       segm_count=1, slot_count=1, u30=0, lod_set_count=1, f38=30.0, f3c=5.0,
                       u40=0, lod_masks=[0, 0, 1, 0])
    ident = [1.0, 0.0, -0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0]
    m.nodes = [HierNode(hash=h, flag=1, first_child=-1, parent=-1, next_sibling=-1, pad=0,
                        local=ident, inv_bind=[1.0 if i % 5 == 0 else 0.0 for i in range(16)],
                        bbox=mn + [1.0] + mx + [1.0])]
    m.materials = [Material(WHEEL_MATERIAL)]
    assert m.materials[0].end == len(WHEEL_MATERIAL)
    m.segm = [Segm(node=0, slot=0, lod_mask=1)]
    m.slots = [0]
    m.geom_items = [("INFO", None), ("INDX", None), ("MESH", mesh)]
    m.items = [("INFO", None), ("HIER", None), ("MTRL", None), ("SEGM", None), ("GEOM", None)]
    return name, h, m


BLOCK_PATH = "blocks\\MC2VR\\mc2vr_P000_Q3.block"


def build_wad():
    files, assets = [], []
    for r in WHEEL_RADII_CM:
        name, h, m = build_wheel_model(r)
        files.append((h, TYPE_MODEL, m.serialize()))
        assets.append((h, (0xFFFF, 0xFFFF, 0xFFFF, 0), ASSET_CLASS_MODEL))
    return wad_write([(BLOCK_PATH, 0, files)], assets)


# ---------------------------------------------------------------------------------------------
# Validation
# ---------------------------------------------------------------------------------------------

def check_geometry(m, name):
    """Sanity of one of our models: index range, strip winding vs normals, bbox, AREA, counts."""
    pg = m.meshes()[0].prmgs()[0]
    st = pg.stream
    V = [struct.unpack_from("<4e2e4e", st.data, st.stride * i) for i in range(st.count)]
    I = struct.unpack("<%dH" % pg.ibuf[0], pg.ibuf[1])
    r = pg.ranges[0]
    assert max(I) == r.max_index == st.count - 1 and min(I) == r.min_index == 0
    assert r.prim_count == len(I) - 2 == pg.area[0]
    tris = out = 0
    for t in range(len(I) - 2):
        a, b, c = I[t:t + 3]
        if len({a, b, c}) < 3:
            continue
        tris += 1
        P = [V[k] for k in (a, b, c)]
        cr = _cross(_sub(P[1][:3], P[0][:3]), _sub(P[2][:3], P[0][:3]))
        if t % 2:
            cr = [-x for x in cr]
        nrm = [sum(P[k][6 + j] for k in range(3)) for j in range(3)]
        out += sum(cr[j] * nrm[j] for j in range(3)) > 0
    # normals outward: rim normals point away from the tube centre circle
    R = int(name.rsplit("_r", 1)[1]) / 100.0
    bad_n = 0
    for v in V[:(RIM_SEGS + 1) * (TUBE_SEGS + 1)]:
        x, y, z = v[:3]
        rho = math.hypot(x, y)
        tube_c = [x / rho * R, y / rho * R, 0.0]
        bad_n += sum((v[k] - tube_c[k]) * v[6 + k] for k in range(3)) <= 0
    mn = [min(v[k] for v in V) for k in range(3)]
    mx = [max(v[k] for v in V) for k in range(3)]
    return dict(verts=st.count, indices=len(I), triangles=tris, front_facing=out, rim_normals_inward=bad_n,
                bbox=[round(x, 4) for x in mn + mx])


def cmd_verify(path, quiet=False):
    w = WadReader(path)
    print(f"{path}: chunks {w.chunks}")
    print(f"  salts {'= stock' if w.salts == TYPE_SALTS else 'DIFFER from stock'}, "
          f"PTHS trailer {'= stock' if w.trailer == PTHS_TRAILER else repr(w.trailer[:20])}")
    max_files = 0
    blocks = {}
    for i, (w0, w1, w2) in enumerate(w.index):
        data = w.block(i)
        files = list(block_files(data))
        max_files = max(max_files, len(files))
        pages = sum(-(-len(f) // 4096) for _, th, f in files if th == TYPE_MODEL)
        assert w1 & 0xFFFFFF == -(-len(data) // SECTOR), "INDX unpacked size"
        p = int(re.search(r"_P(\d+)_Q", w.paths[i]).group(1))
        assert (w1 >> 24) & 0xF == p, "INDX P index"
        print(f"  block {i} {w.paths[i]}: sector {w0:#x} x{w2 & 0xFFFF}, {len(files)} files, "
              f"{len(data)} B unpacked, pages {(w2 >> 16) & 0x7FFF} (models {pages})")
        blocks[i] = files
        for nh, th, f in files:
            if f[:4] == b"UCFX":
                ucfx_read(f)   # checks the tree and the CSUM
            if th == TYPE_MODEL:
                m = Model(f)
                assert m.serialize() == f, "model re-serialization differs"
                name = next((wheel_name(r) for r in WHEEL_RADII_CM if name_hash(wheel_name(r).encode()) == nh), None)
                if name and not quiet:
                    g = check_geometry(m, name)
                    print(f"    {nh:08X} {name}: {len(f)} B, {g}")
    assert w.chunks["CSUM"][1] >= max_files
    for h, q0, q1, q2, q3, cls in w.assets:
        assert q3 in blocks and any(nh == h for nh, _, _ in blocks[q3]), f"ASET {h:08X} not in block {q3}"
    print(f"  ASET {len(w.assets)} entries, all resolve to their Q3 block")


def cmd_roundtrip(path, pat):
    sys.path.insert(0, str(Path(__file__).resolve().parent))
    from wad_extract import Wad
    w = Wad(path)
    rx = re.compile(pat, re.I)
    n = same = 0
    for i, p in enumerate(w.paths):
        if not rx.search(p):
            continue
        for nh, th, f in block_files(w.block(i)):
            if th != TYPE_MODEL:
                continue
            n += 1
            try:
                out = Model(f).serialize()
            except AssertionError as e:
                tail = f[-12:].hex()
                print(f"  {p} {nh:08X}: parse failed: {e} (tail {tail}, {len(f)} B)")
                continue
            ok = out == f
            same += ok
            if not ok:
                k = next((j for j in range(min(len(f), len(out))) if f[j] != out[j]), None)
                print(f"  {p} {nh:08X}: DIFFERS at {k} ({len(f)} vs {len(out)} B)")
    print(f"{n} models, {same} byte-identical")
    return n == same


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    b = sub.add_parser("build")
    b.add_argument("-o", "--out", default=str(Path(__file__).resolve().parent.parent / "build/data/mc2vr.wad"))
    r = sub.add_parser("roundtrip")
    r.add_argument("wad")
    r.add_argument("regex")
    v = sub.add_parser("verify")
    v.add_argument("wad")
    v.add_argument("-q", "--quiet", action="store_true")
    sub.add_parser("list")
    a = ap.parse_args()
    if a.cmd == "build":
        out = Path(a.out)
        out.parent.mkdir(parents=True, exist_ok=True)
        data = build_wad()
        tmp = out.with_suffix(".tmp")
        tmp.write_bytes(data)
        tmp.replace(out)
        print(f"wrote {out} ({len(data)} B, {len(WHEEL_RADII_CM)} models)")
    elif a.cmd == "roundtrip":
        sys.exit(0 if cmd_roundtrip(a.wad, a.regex) else 1)
    elif a.cmd == "verify":
        cmd_verify(a.wad, a.quiet)
    elif a.cmd == "list":
        for r in WHEEL_RADII_CM:
            n = wheel_name(r)
            print(f"{name_hash(n.encode()):08X} {n}")


if __name__ == "__main__":
    main()
