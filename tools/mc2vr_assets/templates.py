"""patch_template assets: rows added to the template database (`world`, the one TDB) for stock
templates, built client-side from the game's own `world` and shipped as an override of it
(docs/mod_assets.md "patch_template"; format and loading: docs/reverse_engineering/tdb_format.md).

  templates/<Name>.toml   the stock template whose `Name` component reads <Name> (unique)
    kind = "patch_template"
    [[<Component>]]       a row added for the template (repeatable): field = value by the
                          component's field names; omitted fields are 0

Only components the template database already has (their readers are the game's); rows of
fixed size (no string fields). The template's `flgs` bitmask gets the component's bit (the runtime
component set), as every stock template with rows of a component has it."""
import struct

from .formats import hash_of, name_hash, ucfx_read, ucfx_write

TYPE_TDB = name_hash(b"TDB")        # 5647C35D
WORLD = name_hash(b"world")          # 50075B3B
ASSET_CLASS_TDB = 17                 # the stock world's ASET class
PATCH_TEMPLATE_FIELDS = {"kind", "id", "_file", "_dir"}

# schm field type -> struct format (8 = inline string: refused; 10 vec3, 11 pose: lists)
FMT = {1: "b", 2: "B", 3: "h", 4: "H", 5: "i", 6: "I", 7: "f", 9: "I"}


class TemplateError(ValueError):
    pass


class Comp:
    """A COMP chunk: info {name, hash, schema version, row count, flags}, schm, data."""

    def __init__(self, chunk):
        self.chunk = chunk
        self.info = chunk.kid("info")
        name, rest = self.info.data.split(b"\0", 1)
        self.name = name.decode()
        self.hash, self.version, self.rows, self.flags = struct.unpack_from("<4I", rest)
        s = chunk.kid("schm").data
        nf, self.row_size = struct.unpack_from("<II", s)
        self.fields = [struct.unpack_from("<4I", s, 8 + 16 * k) for k in range(nf)]  # type, hash, 0, offset
        self.data = chunk.kid("data")

    def groups(self):
        """[(template ids, row bytes)] (fixed-size rows only)."""
        d, p, out = self.data.data, 0, []
        while p < len(d):
            n = struct.unpack_from("<I", d, p)[0]
            ids = struct.unpack_from(f"<{n}I", d, p + 4)
            p += 4 + 4 * n
            out.append((ids, d[p:p + self.row_size]))
            p += self.row_size
        return out

    def row(self, values, at):
        """A row from {field name: value}: names hashed (folded) against the schema's field hashes."""
        if self.flags & 1:
            raise TemplateError(f"{at}: {self.name} is a link component (rows carry a child template): not supported yet")
        if any(t == 8 for t, _, _, _ in self.fields):
            raise TemplateError(f"{at}: {self.name} has string fields: not supported")
        by_hash = {h: (t, off) for t, h, _, off in self.fields}
        row = bytearray(self.row_size)
        for k, v in values.items():
            f = by_hash.get(name_hash(k.encode()))
            if f is None:
                raise TemplateError(f"{at}: {self.name} has no field {k!r}")
            t, off = f
            try:
                if off >> 24:   # bitfield: width << 24 | bit << 16 | byte offset
                    width, bit, byte = off >> 24, (off >> 16) & 0xFF, off & 0xFFFF
                    word = struct.unpack_from("<I", row, byte)[0]
                    mask = ((1 << width) - 1) << bit
                    word = (word & ~mask) | ((int(v) << bit) & mask)
                    struct.pack_into("<I", row, byte, word)
                elif t == 10:
                    struct.pack_into("<3f", row, off, *map(float, v))
                elif t == 11:
                    struct.pack_into("<8f", row, off, *map(float, v))
                elif t == 7:
                    struct.pack_into("<f", row, off, float(v))
                elif t in (5, 6, 9) and isinstance(v, str):
                    struct.pack_into("<I", row, off, hash_of(v))   # a name (hashed) or 8 hex digits
                else:
                    struct.pack_into("<" + FMT[t], row, off, int(v))
            except (TypeError, ValueError, struct.error) as err:
                raise TemplateError(f"{at}: field {k}: {err}") from None
        return bytes(row)

    def add(self, template, row):
        self.data.data += struct.pack("<II", 1, template) + row
        self.rows += 1
        name = self.info.data.split(b"\0", 1)[0]
        self.info.data = name + b"\0" + struct.pack("<4I", self.hash, self.version, self.rows, self.flags)


class World:
    """The template database `world`, editable."""

    def __init__(self, data):
        self.roots = ucfx_read(data)
        self.comps = {}
        for c in self.roots:
            if c.tag == "COMP":
                comp = Comp(c)
                self.comps[comp.name] = comp
        flgt = self._root("flgt").data
        n, p, self.bits = struct.unpack_from("<I", flgt)[0], 4, {}
        for i in range(n):
            e = flgt.index(b"\0", p + 4)
            self.bits[flgt[p + 4:e].decode()] = i
            p = e + 1
        self.names = {}
        name = self.comps["Name"]
        nh = name_hash(b"NAME")
        # Name rows: variable size, fields back to back in offset order (NAME, a string, then
        # an 8-bit field in the stock data).
        fields = sorted(name.fields, key=lambda f: f[3])
        assert any(t == 8 and h == nh for t, h, _, _ in fields) and all(t in FMT or t == 8 for t, _, _, _ in fields)
        d, p = name.data.data, 0
        while p < len(d):
            cnt = struct.unpack_from("<I", d, p)[0]
            ids = struct.unpack_from(f"<{cnt}I", d, p + 4)
            p += 4 + 4 * cnt
            text = None
            for t, h, _, _ in fields:
                if t == 8:
                    e = d.index(b"\0", p)
                    if h == nh:
                        text = d[p:e].decode("latin-1")
                    p = e + 1
                else:
                    p += struct.calcsize(FMT[t])
            for i in ids:
                self.names.setdefault(text, []).append(i)

    def _root(self, tag):
        return next(c for c in self.roots if c.tag == tag)

    def template(self, name, at):
        ids = self.names.get(name, [])
        if len(ids) != 1:
            raise TemplateError(f"{at}: {len(ids)} templates are named {name!r} (one wanted)")
        return ids[0]

    def set_flag(self, template, component, at):
        bit = self.bits.get(component)
        if bit is None:
            raise TemplateError(f"{at}: {component} isn't in the flgt type list")
        flgs = self._root("flgs")
        d = bytearray(flgs.data)
        n = struct.unpack_from("<I", d)[0]
        for i in range(n):
            if struct.unpack_from("<I", d, 4 + 36 * i)[0] == template:
                d[8 + 36 * i + bit // 8] |= 1 << (bit % 8)
                flgs.data = bytes(d)
                return
        raise TemplateError(f"{at}: template {template:08X} has no flgs entry")

    def serialize(self):
        return ucfx_write(self.roots)


def patch_world(stock, patches):
    """The edited `world` bytes: stock with every patch_template's rows added (in asset order)."""
    w = World(stock)
    if w.serialize() != stock:
        raise TemplateError("the stock world doesn't round-trip")
    for a in patches:
        at = a["_file"]
        extra = {k for k in a if k not in PATCH_TEMPLATE_FIELDS and k not in w.comps}
        if extra:
            raise TemplateError(f"{at}: unknown component(s) or field(s) {sorted(extra)}")
        tmpl = w.template(a["id"], at)
        n = 0
        for comp_name, rows in a.items():
            if comp_name in PATCH_TEMPLATE_FIELDS:
                continue
            if not isinstance(rows, list) or not all(isinstance(r, dict) for r in rows):
                raise TemplateError(f"{at}: [[{comp_name}]]: an array of tables (one per row)")
            comp = w.comps[comp_name]
            for k, r in enumerate(rows):
                comp.add(tmpl, comp.row(r, f"{at} [[{comp_name}]] #{k + 1}"))
                n += 1
            w.set_flag(tmpl, comp_name, at)
        if n == 0:
            raise TemplateError(f"{at}: no rows")
    return w.serialize()
