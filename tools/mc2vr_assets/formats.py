"""The engine's container and model formats: UCFX chunk trees, the typed Model data model
(ModelResource_Load and its chunk readers), blocks and the wad (writer and reader), and the stock
round trip that validates the data model. Formats: docs/reverse_engineering/asset_pipeline.md,
wad_format.md, tdb_format.md (UCFX)."""
import re
import struct
import sys
import zlib
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
from tdb_dump import name_hash  # noqa: E402  (the engine's Lti_LazyNameHash)

SECTOR = 0x8000
TYPE_MODEL = name_hash(b"Model")       # 5B724250
TYPE_TEXTURE = name_hash(b"texture")   # F011157A
ASSET_CLASS_MODEL = 19                 # ASET type class of a Model (vz.wad: 3007 entries)


def hash_of(name):
    """A name hash from a name, or from 8 hex digits (a hash whose name is unknown)."""
    if isinstance(name, int):
        return name
    if re.fullmatch(r"[0-9A-Fa-f]{8}", name):
        return int(name, 16)
    return name_hash(name.encode())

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


# The serialized PgMaterial flag word (u16), as names: (name, field mask, value). PgMaterial_Read
# unpacks it with PgMaterial_UnpackFlags (0x0084f0e0) into the runtime word PgMaterial +0xa0 (bits
# moved, "rt" below); bits 12-15 are dropped there (never set in stock data: 16,161 materials of
# vz.wad, shell.wad, Loading.wad), so the mod carries its own flags there. A field of several bits is an enum:
# value 0 has no name (opaque, source ONE). Evidence and the stock census:
# docs/reverse_engineering/asset_pipeline.md "Material flags".
MATERIAL_FLAGS = [
    # Blend mode, bits 0-2 (rt one-hot 0x1/0x2/0x4/0x8; 0 = opaque, 5-7 unpack to 0).
    # RenderShell_PickPass_Material 0x00858590: BLENDOP / SRCBLEND / DESTBLEND; any mode: no z write
    # in the depth/shadow pickers 0x00858870, skipped by the depth-prepass emitters, record type 8
    # (translucent) in PgMaterial_BindScratchAndViewType 0x00854749.
    ("alpha_blend", 0x0007, 0x0001),          # ADD, SRCALPHA / INVSRCALPHA (stock: glass)
    ("additive", 0x0007, 0x0002),             # ADD, src factor (below) / ONE; fog colour zeroed (SubmitToGPU)
    ("subtractive", 0x0007, 0x0003),          # SUBTRACT, src factor / ONE (never in stock data)
    ("reverse_subtractive", 0x0007, 0x0004),  # REVSUBTRACT, src factor / ONE (never in stock data)
    # rt 0x40: ALPHATESTENABLE, GREATER 0x4d (PickPass_Material, 0_4, 1_3_7); record type 6 / depth type 2.
    ("alpha_test", 0x0008, 0x0008),
    # rt 0x80: CULLMODE NONE instead of the pass's cull (PickPass_Material / 0_4 / 1_3_7).
    ("two_sided", 0x0010, 0x0010),
    # Source factor of additive / subtractive / reverse_subtractive, bits 5-6 (rt 0x10/0x20,
    # PickPass_Material tables 0x00ce7d28 / 0x00ce7d38); 3 overrides any blend mode with
    # ADD, ONE / INVSRCALPHA. Never in stock data.
    ("src_alpha", 0x0060, 0x0020),            # SRCALPHA
    ("src_dest_alpha", 0x0060, 0x0040),       # DESTALPHA
    ("premultiplied", 0x0060, 0x0060),        # ONE / INVSRCALPHA
    # rt 0x100: the shadow emitters (MeshBatch_EmitShadow 0x00478c90, SkinBatch_EmitShadow, FUN_0047a940)
    # draw only materials with it.
    ("cast_shadow", 0x0080, 0x0080),
    # rt 0x200: texture 0 replaced by a render-shell texture (PgMaterial_Read; stock texture 0 is 0),
    # record type 9 (scene copy mid-scene), no depth prepass. Stock: only PgDiffRefractNormFP.
    ("refraction", 0x0100, 0x0100),
    # rt 0x400: skipped by the scene emitters (MeshBatch_EmitScene 0x004787f0, FUN_00478b80,
    # SkinBatch_EmitScene, FUN_0047a7a0) and the depth prepass; the shadow emitters still draw it.
    ("hidden", 0x0200, 0x0200),
    # rt 0x800: record type 11 (0x00854749: chosen before the material-opacity < 1 check), stored
    # as type 6 (the alpha-test / opaque bucket) by PgPrimitiveScratchRecord_Submit 0x00854910
    # before the instance-fade check (view entry opacity < 1 -> type 8): a fading material stays
    # in the opaque / alpha-test pass instead of being drawn blended. Not the alpha test itself
    # (alpha_test, which 81 of its 82 stock uses also set). Stock: PgFastFP vegetation.
    ("no_fade_blend", 0x0400, 0x0400),
    # rt 0x4000: the depth prepass (MeshBatch_EmitDepthPrepass 0x00478fd0, SkinBatch_EmitDepthPrepass)
    # draws it as record type 10 = stencil mode 1 (write 1, ALWAYS / REPLACE). Nothing tests that
    # stencil. Stock: the 15 boat hull caps (a flat up-facing cap over the open hull, in a PRMG's
    # merged list only, which no PC emitter draws for it: dead in the PC build).
    # docs/reverse_engineering/water_stencil.md.
    ("stencil_mask", 0x0800, 0x0800),
    # Mod flag: the stock unpack drops bit 12; the mod's PgMaterial_UnpackFlags carries it to the free
    # runtime bit 0x8000. Drawn in third person only, hidden in the owner's first-person view; the
    # shadow stays. Set by a model override (kind = "model") on a player model's head materials (docs/head_hiding.md).
    ("first_person_hidden", 0x1000, 0x1000),
]
MATERIAL_FLAG_NAMES = {n: (mask, val) for n, mask, val in MATERIAL_FLAGS}


def material_flags_names(word):
    """The flag word as an asset file's `flags` list: a name per named field value, then the
    remaining bits (bits 13-15, unnamed enum values) as one integer. Canonical: material_flags_word inverts it."""
    out, rest = [], word
    for n, mask, val in MATERIAL_FLAGS:
        if word & mask == val:
            out.append(n)
            rest &= ~mask
    return out + ([rest] if rest else [])


def material_flags_word(flags):
    """An asset file's `flags` (a list of names and integers) as the flag word. The list must be
    canonical, as `materials` prints it: one name per field, an integer only for bits no name
    covers (e.g. 0x2000; not 0x80, that is "cast_shadow")."""
    if not isinstance(flags, list):
        raise ValueError(f"flags {flags!r}: a list of names (and integers for unnamed bits)")
    word = 0
    for f in flags:
        if isinstance(f, str):
            if f not in MATERIAL_FLAG_NAMES:
                raise ValueError(f"flag {f!r} unknown (known: {', '.join(MATERIAL_FLAG_NAMES)})")
            mask, val = MATERIAL_FLAG_NAMES[f]
            if word & mask:
                raise ValueError(f"flags {flags!r}: {f!r} conflicts with another entry of its field")
        elif isinstance(f, int) and not isinstance(f, bool) and 0 < f <= 0xFFFF:
            mask = val = f
            if word & mask:
                raise ValueError(f"flags {flags!r}: {f:#x} overlaps another entry")
        else:
            raise ValueError(f"flag {f!r}: a name or an integer 1..0xffff")
        word |= val
    canon = material_flags_names(word)
    if sorted(map(str, canon)) != sorted(map(str, flags)):
        raise ValueError(f"flags {flags!r}: write it as {canon!r} (integers only for unnamed bits)")
    return word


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


    def find_file(self, name, type_hash=TYPE_MODEL):
        """A file by name (or hex hash) through the ASET table, as the engine finds it: the asset's
        Q3 block (else its best quality), then the file in that block. None if absent."""
        h = hash_of(name)
        for nh, *q, cls in self.assets:
            if nh != h:
                continue
            for b in reversed(q):
                if b != 0xFFFF:
                    for fh, th, f in block_files(self.block(b)):
                        if fh == h and th == type_hash:
                            return f
        return None

    def load_model(self, name):
        """A stock Model by name or hash (to copy a material, or to override it: models.py)."""
        f = self.find_file(name)
        if f is None:
            raise KeyError(f"no Model {name} in {self.f.name}")
        return Model(f)


def roundtrip(path, pat):
    """Parse every Model in the blocks whose path matches `pat` and re-serialize it through the
    data model; byte compare. Returns (models, byte-identical)."""
    w = WadReader(path)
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
                print(f"  {p} {nh:08X}: parse failed: {e} (tail {f[-12:].hex()}, {len(f)} B)")
                continue
            ok = out == f
            same += ok
            if not ok:
                k = next((j for j in range(min(len(f), len(out))) if f[j] != out[j]), None)
                print(f"  {p} {nh:08X}: DIFFERS at {k} ({len(f)} vs {len(out)} B)")
    return n, same
