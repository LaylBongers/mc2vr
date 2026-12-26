"""Template assets: stock templates of the template database (`world`, the one TDB) overridden in
place or derived, resolved by the inheritance rule (inherit.py) and written into a copy of the
game's own `world`, shipped as an override of it (docs/mod_assets.md "template"; format and loading:
docs/reverse_engineering/tdb_format.md).

  templates/<Name>.toml   kind = "template", inherits = "<stock template Name>"
                          <Name> = the inherited Name: an in-place override; another Name: a new
                          template derived from it (`id` required)
    [<Component>]         a single-row component: its fields
    [<Component>.<row>]   a multi-row component (some stock template has several rows of it, or a
                          link component): keyed rows, the inherited ones by position (`0`, `1`, ...
                          in stock data order), new ones by a word

Fields by name (hashed, case-folded) or 8 hex digits; 32-bit values a number, a name (hashed) or
8 hex digits. The template's resolved components are its `flgs` set (the component types it has);
a component without fields (`Carryable`) is an empty table.
"""
import struct

from .formats import hash_of, name_hash, ucfx_read, ucfx_write
from .inherit import InheritError, Leaf, Schema, Source, Table, resolve

TYPE_TDB = name_hash(b"TDB")        # 5647C35D
WORLD = name_hash(b"world")          # 50075B3B
ASSET_CLASS_TDB = 17                 # the stock world's ASET class

# schm field type -> struct format (8 = inline string; 10 vec3, 11 pose: lists of floats)
FMT = {1: "b", 2: "B", 3: "h", 4: "H", 5: "i", 6: "I", 7: "f", 9: "I"}
LISTS = {10: 3, 11: 8}
# Components whose rows the tool carries as raw bytes, not editable: Name (variable-size rows,
# written by the tool: a derived template's name) and NetCategoryInfo (2-byte rows its schm
# offsets don't describe: 2,750 groups parse exactly at 2 bytes; not in flgt).
MANAGED = "Name"
OPAQUE_ROW = {"NetCategoryInfo": 2}
NEW_IDS = (0x8000F000, 0x90000000)   # derived template ids: above every stock 0x8000xxxx (max B3C4)


class TemplateError(ValueError):
    pass


class Comp:
    """A COMP chunk: info {name, hash, schema version, row count, flags}, schm, data = row groups
    {u32 n, n template ids, one row}; info's row count = the number of groups."""

    def __init__(self, chunk):
        self.chunk = chunk
        self.info = chunk.kid("info")
        name, rest = self.info.data.split(b"\0", 1)
        self.name = name.decode()
        self.hash, self.version, self.nrows, self.flags = struct.unpack_from("<4I", rest)
        s = chunk.kid("schm").data
        nf, self.row_size = struct.unpack_from("<II", s)
        self.fields = [struct.unpack_from("<4I", s, 8 + 16 * k) for k in range(nf)]  # type, hash, 0, offset
        self.by_hash = {h: (t, off) for t, h, _, off in self.fields}
        self.opaque = self.name == MANAGED or self.name in OPAQUE_ROW
        self.data = chunk.kid("data")
        self.groups = self._parse(self.data.data)
        assert len(self.groups) == self.nrows, self.name
        self.dirty = False

    def _parse(self, d):
        out, p = [], 0
        ordered = sorted(self.fields, key=lambda f: f[3])
        while p < len(d):
            n = struct.unpack_from("<I", d, p)[0]
            ids = list(struct.unpack_from(f"<{n}I", d, p + 4))
            p += 4 + 4 * n
            if self.name == MANAGED:   # fields back to back in offset order, strings NUL-terminated
                e = p
                for t, _, _, _ in ordered:
                    e = d.index(b"\0", e) + 1 if t == 8 else e + struct.calcsize(FMT[t])
            elif self.name in OPAQUE_ROW:
                e = p + OPAQUE_ROW[self.name]
            else:
                e = min(p + self.row_size, len(d))   # PointLocation's one row is short (33 of 36 B)
            out.append([ids, d[p:e]])
            p = e
        return out

    def rows(self, tid):
        return [row for ids, row in self.groups if tid in ids]

    def set_rows(self, tid, rows):
        """The template's rows replaced: its id leaves every group (a group left empty is dropped),
        then one single-id group per row is appended."""
        groups = [[ [i for i in ids if i != tid], row] for ids, row in self.groups]
        groups = [g for g in groups if g[0]]
        if rows and groups and len(groups[-1][1]) < self.row_size and not self.opaque:
            groups[-1][1] = groups[-1][1].ljust(self.row_size, b"\0")   # no longer last: full size
        self.groups = groups + [[[tid], r] for r in rows]
        self.dirty = True

    def serialize(self):
        if self.dirty:
            self.data.data = b"".join(struct.pack(f"<{len(ids) + 1}I", len(ids), *ids) + row
                                      for ids, row in self.groups)
            name = self.info.data.split(b"\0", 1)[0]
            self.info.data = name + b"\0" + struct.pack("<4I", self.hash, self.version, len(self.groups), self.flags)

    # -- fields -----------------------------------------------------------------------------------

    def decode(self, row):
        """{field hash: value} of a fixed-size row (a short row reads as zero-padded)."""
        row = row.ljust(self.row_size, b"\0")
        out = {}
        for t, h, _, off in self.fields:
            if off >> 24:   # bitfield: width << 24 | bit << 16 | byte offset, in a word of the type
                word = struct.unpack_from("<" + FMT[t].upper(), row, off & 0xFFFF)[0]
                out[h] = (word >> ((off >> 16) & 0xFF)) & ((1 << (off >> 24)) - 1)
            elif t in LISTS:
                out[h] = [round_f32(x) for x in struct.unpack_from(f"<{LISTS[t]}f", row, off)]
            elif t == 7:
                out[h] = round_f32(struct.unpack_from("<f", row, off)[0])
            elif t in (6, 9):
                out[h] = f"{struct.unpack_from('<I', row, off)[0]:08X}"
            else:
                out[h] = struct.unpack_from("<" + FMT[t], row, off)[0]
        return out

    def put(self, row, h, v):
        """Writes field `h` = authored value `v` into the bytearray `row`."""
        t, off = self.by_hash[h]
        if isinstance(v, bool):
            v = int(v)
        if off >> 24:
            if not isinstance(v, int):
                raise ValueError(f"{v!r}: an integer")
            width, bit, byte = off >> 24, (off >> 16) & 0xFF, off & 0xFFFF
            f = "<" + FMT[t].upper()
            if not 0 <= v < 1 << width:
                raise ValueError(f"{v} doesn't fit {width} bit(s)")
            word = struct.unpack_from(f, row, byte)[0]
            mask = ((1 << width) - 1) << bit
            struct.pack_into(f, row, byte, (word & ~mask) | (v << bit))
        elif t in LISTS:
            if not (isinstance(v, list) and len(v) == LISTS[t] and all(isinstance(x, (int, float)) for x in v)):
                raise ValueError(f"{v!r}: {LISTS[t]} numbers ({'vec3' if t == 10 else 'pose: pos3, serial, quat4'})")
            struct.pack_into(f"<{LISTS[t]}f", row, off, *map(float, v))
        elif t == 7:
            if not isinstance(v, (int, float)):
                raise ValueError(f"{v!r}: a number")
            struct.pack_into("<f", row, off, float(v))
        elif t in (5, 6, 9) and isinstance(v, str):
            struct.pack_into("<I", row, off, hash_of(v))   # a name (hashed) or 8 hex digits
        elif isinstance(v, int):
            struct.pack_into("<" + FMT[t], row, off, v)
        else:
            raise ValueError(f"{v!r}: a number" + (", a name or 8 hex digits" if t in (5, 6, 9) else ""))


def stock_world(game_data):
    """The stock `world` TDB's bytes from <game_data>/vz.wad."""
    from pathlib import Path
    from .formats import WadReader
    data = WadReader(Path(game_data) / "vz.wad").find_file("world", TYPE_TDB)
    if data is None:
        raise TemplateError("no `world` TDB in vz.wad")
    return data


def round_f32(x):
    """A float32 as the shortest decimal that reads back to it (for dumps; exact on re-encode)."""
    for n in range(6, 18):
        s = float(f"{x:.{n}g}")
        if struct.pack("<f", s) == struct.pack("<f", x):
            return s
    return x


class World:
    """The template database `world`, editable."""

    def __init__(self, data):
        self.roots = ucfx_read(data)
        self.comps = {c.name: c for c in (Comp(r) for r in self.roots if r.tag == "COMP")}
        flgt = self._root("flgt").data
        n, p, self.bits = struct.unpack_from("<I", flgt)[0], 4, {}
        for i in range(n):
            e = flgt.index(b"\0", p + 4)
            self.bits[flgt[p + 4:e].decode()] = i
            p = e + 1
        f = self._root("flgs").data
        self.flgs = {struct.unpack_from("<I", f, 4 + 36 * i)[0]: bytearray(f[8 + 36 * i:40 + 36 * i])
                     for i in range(struct.unpack_from("<I", f)[0])}
        self.flgs_order = list(self.flgs)
        u = self._root("UNIQ").data
        self.uniq = list(struct.unpack_from(f"<{struct.unpack_from('<I', u)[0]}I", u, 4))
        self.flgs_dirty = self.uniq_dirty = False
        self.names = {}
        name = self.comps[MANAGED]
        assert [t for t, _, _, _ in sorted(name.fields, key=lambda f: f[3])][0] == 8
        for ids, row in name.groups:
            text = row[:row.index(b"\0")].decode("latin-1")
            for i in ids:
                self.names.setdefault(text, []).append(i)
        # multi-row components: some template has several rows, or rows carry a child (links)
        self.multi = set()
        for c in self.comps.values():
            seen = set()
            for ids, _ in c.groups:
                if c.flags & 1 or seen & set(ids):
                    self.multi.add(c.name)
                    break
                seen.update(ids)

    def _root(self, tag):
        return next(c for c in self.roots if c.tag == tag)

    def template(self, name):
        ids = self.names.get(name, [])
        if len(ids) != 1:
            raise InheritError(f"{len(ids)} templates are named {name!r} (one wanted)")
        return ids[0]

    def has_flag(self, tid, comp):
        b = self.bits[comp]
        m = self.flgs.get(tid)
        return bool(m and m[b // 8] >> (b % 8) & 1)

    def set_flag(self, tid, comp, on):
        if tid not in self.flgs:
            raise TemplateError(f"template {tid:08X} has no flgs entry")
        b = self.bits[comp]
        if on:
            self.flgs[tid][b // 8] |= 1 << (b % 8)
        else:
            self.flgs[tid][b // 8] &= ~(1 << (b % 8)) & 0xFF
        self.flgs_dirty = True

    def add_template(self, tid):
        """A new id in UNIQ and flgs (empty set), each at its sorted place (both lists are sorted
        ascending in the stock data)."""
        self.uniq = sorted(self.uniq + [tid])
        self.flgs[tid] = bytearray(32)
        self.flgs_order = sorted(self.flgs_order + [tid])
        self.uniq_dirty = self.flgs_dirty = True

    def serialize(self):
        for c in self.comps.values():
            c.serialize()
        if self.flgs_dirty:
            self._root("flgs").data = struct.pack("<I", len(self.flgs_order)) + b"".join(
                struct.pack("<I", i) + bytes(self.flgs[i]) for i in self.flgs_order)
        if self.uniq_dirty:
            self._root("UNIQ").data = struct.pack(f"<{len(self.uniq) + 1}I", len(self.uniq), *self.uniq)
        return ucfx_write(self.roots)


class TemplateSchema(Schema):
    """Template keys: component -> (row ->) field; see the module docstring."""
    kind = "template"
    meta = ("id",)

    def __init__(self, world, field_names=None):
        self.w = world                     # the stock world (read only)
        self.field_names = field_names or {}

    def _field(self, comp, key, value):
        c = self.w.comps[comp]
        h = hash_of(key)
        if h not in c.by_hash:
            raise InheritError(f"{comp} has no field {key!r}")
        if isinstance(value, dict):
            raise InheritError(f"{comp}.{key}: a field, not a table")
        if value is not None:
            try:
                c.put(bytearray(c.row_size), h, value)
            except (ValueError, struct.error) as err:
                raise InheritError(f"{comp}.{key}: {err}") from None
        return h, key

    def canon(self, path, key, value):
        if not path:
            if key not in self.w.comps and key not in self.w.bits:
                raise InheritError(f"{key!r} isn't a component of the template database")
            if key == MANAGED or key in OPAQUE_ROW:
                raise InheritError(f"{key}: not editable ({'the file name is the Name' if key == MANAGED else 'raw rows'})")
            if value is not None and not isinstance(value, dict):
                raise InheritError(f"{key}: a table ([{key}])")
            return key, key
        comp = path[0]
        if comp not in self.w.comps:
            raise InheritError(f"{comp} has no fields (an empty [{comp}] gives the template the component)")
        if comp in self.w.multi:
            if len(path) == 1:
                if value is not None and not isinstance(value, dict):
                    raise InheritError(f"{comp} has several rows per template: key its rows ([{comp}.0], [{comp}.<name>])")
                return str(key), str(key)
            if len(path) == 2:
                return self._field(comp, key, value)
        elif len(path) == 1:
            if isinstance(value, dict):
                raise InheritError(f"{comp} has one row per template: [{comp}] holds its fields ({key!r} isn't one)")
            return self._field(comp, key, value)
        raise InheritError(f"{'.'.join(map(str, path))}.{key}: too deep")

    def removable(self, path):
        if len(path) == 1 or (len(path) == 2 and path[0] in self.w.multi):
            return None
        return "a field can't be removed (every row holds every field: set it)"

    def stock(self, name, asset=None):
        w = self.w
        tid = w.template(name)
        src = Source(f"stock {name} ({tid:08X})", stock=True)
        t = Table(src)
        for cname, c in w.comps.items():
            rows = c.rows(tid)
            flagged = cname in w.bits and w.has_flag(tid, cname)
            if not rows and not flagged:
                continue
            if cname in w.multi:
                ct = Table(src)
                for k, row in enumerate(rows):
                    ct.items[str(k)] = self._row(c, row, src)
                    ct.names[str(k)] = str(k)
            else:
                ct = self._row(c, rows[0] if rows else None, src)
            t.items[cname] = ct
            t.names[cname] = cname
        for cname in w.bits:
            if cname not in w.comps and w.has_flag(tid, cname):
                t.items[cname] = Table(src)
                t.names[cname] = cname
        return t

    def _row(self, c, row, src):
        rt = Table(src, base=row)
        if row is not None and not c.opaque:
            for h, v in c.decode(row).items():
                rt.items[h] = Leaf(v, src)
                rt.names[h] = self.field_names.get(h, f"{h:08X}")
        return rt

    def check(self, t, at):
        """Post-resolution rules: new rows of a multi-row component are named with words (numbers
        are the inherited rows' positions)."""
        for cname, ct in t.items.items():
            if cname in self.w.multi:
                for k, rt in ct.items.items():
                    if not rt.source.stock and k.isdigit():
                        raise InheritError(f"{at}: [{cname}.{k}]: no inherited row {k} (numbers name the "
                                           f"inherited rows by position; name a new row with a word)")

    def describe(self, header, table):
        if not header or header[0] not in (MANAGED, *OPAQUE_ROW) or table.base is None:
            return None
        if header[0] == MANAGED:
            return f"{table.base.split(bytes(1))[0].decode('latin-1')!r}: not editable (a derived template's is its file name)"
        return f"raw row, {len(table.base)} B: not editable"


def encode_rows(c, ct, multi, new_name=None):
    """[row bytes] of a resolved component table (None: the template doesn't have it). A row is
    its inherited bytes (or zeros) with the fields a layer above stock sets written over them."""
    if ct is None:
        return []
    tables = list(ct.items.values()) if multi else ([ct] if ct.base is not None or ct.items else [])
    out = []
    for rt in tables:
        if c.opaque:
            if rt.base is None:
                raise TemplateError(f"{c.name}: rows can't be created")
            row = rt.base
            if c.name == MANAGED and new_name is not None:
                row = new_name.encode("latin-1") + row[row.index(b"\0"):]
            out.append(row)
            continue
        row = bytearray(rt.base if rt.base is not None else bytes(c.row_size))
        for h, leaf in rt.items.items():
            if not leaf.source.stock:
                if len(row) < c.row_size:
                    row = row.ljust(c.row_size, b"\0")
                c.put(row, h, leaf.value)
        out.append(bytes(row))
    return out


def template_id(a):
    v = a.get("id")
    if isinstance(v, str) and len(v) == 8:
        try:
            v = int(v, 16)
        except ValueError:
            pass
    if not isinstance(v, int) or isinstance(v, bool) or not NEW_IDS[0] <= v < NEW_IDS[1]:
        raise TemplateError(f"{a['_file']}: a derived template needs `id` = 8 hex digits in "
                            f"{NEW_IDS[0]:08X}..{NEW_IDS[1] - 1:08X} (negative ids, above every stock one)")
    return v


def build_world(stock, templates, assets, field_names=None):
    """(edited `world` bytes, [(asset, template id, components rewritten, flags changed)]):
    the stock world with every template asset written (overrides first, then derived ones, each in
    file order). Only components whose resolved rows differ from the template's current rows are
    rewritten; the rest of the file stays byte-identical."""
    sw = World(stock)
    if sw.serialize() != stock:
        raise TemplateError("the stock world doesn't round-trip")
    out = World(stock)
    schema = TemplateSchema(sw, field_names)
    report = []
    order = [a for a in templates if a.get("inherits") == a["_name"]] + \
            [a for a in templates if a.get("inherits") != a["_name"]]
    for a in order:
        try:
            report.append(_write(out, sw, schema, a, assets))
        except InheritError as err:
            raise TemplateError(str(err)) from None
    return out.serialize(), report


def _write(out, sw, schema, a, assets):
    """Writes one template asset into `out`: (asset, id, components rewritten, flag bits changed).
    A derived template gets its id in UNIQ and flgs and a Name row (its parent's, renamed); then,
    for an override as for a derived one, each component whose resolved rows differ from the
    template's current ones is rewritten (Comp.set_rows) and its flgs bits follow the resolved
    component set."""
    at = a["_file"]
    t = resolve(a, schema, assets)
    schema.check(t, at)
    new_name = None
    if a.get("inherits") == a["_name"]:
        if "id" in a:
            raise TemplateError(f"{at}: no `id`: an in-place override keeps the stock template's")
        tid = sw.template(a["_name"])
    else:
        if a["_name"] in sw.names:
            raise TemplateError(f"{at}: {a['_name']} is a stock template: a derived template needs a "
                                f"new Name (to override it, inherits = \"{a['_name']}\")")
        tid = template_id(a)
        if tid in out.uniq:
            raise TemplateError(f"{at}: id {tid:08X} is taken")
        out.add_template(tid)
        new_name = a["_name"]
    comps, flags = [], 0
    for cname, c in out.comps.items():
        try:
            rows = encode_rows(c, t.get(cname), cname in sw.multi, new_name)
        except (ValueError, struct.error) as err:
            raise TemplateError(f"{at}: [{cname}]: {err}") from None
        if rows != c.rows(tid):
            c.set_rows(tid, rows)
            comps.append(cname)
    for cname in out.bits:
        want = cname in t
        if out.has_flag(tid, cname) != want:
            out.set_flag(tid, cname, want)
            flags += 1
    return a, tid, comps, flags
