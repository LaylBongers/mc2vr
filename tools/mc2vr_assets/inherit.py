"""Asset inheritance: one rule for every inheriting kind (docs/mod_assets.md "Inheritance").

Keyed tables are deep-merged: a table merges key by key (a key a layer sets replaces the value
below it, unset keys are inherited) at every level; any other value is a leaf and replaces the one
below it whole (numbers, strings, lists that are one value: a vec3, a pose, a material's `flags`,
and arrays of rows: ordered rows, e.g. a template's multi-row component, are an array of tables, set
as a whole). Which keys are tables, row arrays and leaves is fixed by each kind's schema, never
chosen by the author.

An asset resolves as layers, in order: its parent resolved (`inherits`: the stock asset of that
name, or one of ours) -> each `include`d fragment -> `remove` (explicit deletions of inherited
keys) -> the asset's own keys. Every resolved key remembers the layer that set it (`Source`): the
editor shows inherited vs overridden values from it, the encoders write only what a layer above
stock set, so everything else stays byte-identical.

A kind plugs in a `Schema`: `canon(path, key, value)` maps an authored key to its canonical key (a
component name, a row key, a field's name hash, ...) and checks the value's shape; `stock(name)`
gives a stock asset as the bottom layer; `removable(path)` says whether a key may be removed;
`rows(path)` says whether the key at `path` is an array of rows.
"""


class InheritError(ValueError):
    pass


class Source:
    """The layer a resolved key came from: a stock asset or one of our files."""

    def __init__(self, label, stock=False):
        self.label, self.stock = label, stock

    def __repr__(self):
        return self.label


class Leaf:
    __slots__ = ("value", "source")

    def __init__(self, value, source):
        self.value, self.source = value, source


class Table:
    """A resolved table: canonical key -> Table | Leaf, in resolved order (inherited keys first,
    new keys in the order the layers add them). `rows`: an array of rows (keys "0", "1", ... in
    array order: the order is data, rows are written in it), replaced whole by a layer setting it."""

    def __init__(self, source, base=None, rows=False):
        self.items = {}
        self.names = {}       # canonical key -> the key as written (for messages and dumps)
        self.source = source  # the layer that created the table
        self.base = base      # opaque data a stock layer attaches (a row's stock bytes, ...)
        self.rows = rows

    def copy(self):
        t = Table(self.source, self.base, self.rows)
        t.names = dict(self.names)
        t.items = {k: v.copy() if isinstance(v, Table) else Leaf(v.value, v.source) for k, v in self.items.items()}
        return t

    def get(self, key, default=None):
        return self.items.get(key, default)

    def __contains__(self, key):
        return key in self.items

    def name(self, key):
        return self.names.get(key, str(key))

    def leaves(self):
        return {k: v.value for k, v in self.items.items() if isinstance(v, Leaf)}


class Schema:
    """What a kind supplies to the resolver."""
    kind = None
    meta = ()          # top-level fields that aren't content (besides kind/inherits/include/remove)

    def canon(self, path, key, value):
        """(canonical key, display name) of `key` under the canonical `path`; raises InheritError
        on an unknown key or a value of the wrong shape (a table where a leaf belongs or back)."""
        raise NotImplementedError

    def stock(self, name, asset):
        """The stock asset `name` as a Table (every key's source a stock Source)."""
        raise NotImplementedError

    def removable(self, path):
        """None if the canonical `path` may be removed, else the reason it can't."""
        return None

    def rows(self, path):
        """Whether the key at the canonical `path` is an array of rows (tables)."""
        return False


def layer(d, source, schema, path=(), shown=()):
    """An authored TOML table as a Table of canonical keys (`shown`: the path as written, formatted
    segments, for messages)."""
    t = Table(source)
    for k, v in d.items():
        try:
            ck, disp = schema.canon(path, k, v)
        except InheritError as err:
            if len(path) < 2:
                raise
            raise InheritError(f"[{'.'.join(shown)}] {err}") from None
        if ck in t.items:
            raise InheritError(f"[{fmt_path(path, disp)}]: given twice (as {t.names[ck]!r} and {k!r})")
        t.names[ck] = disp
        if schema.rows(path + (ck,)):   # an array of rows (canon checked: a list of tables)
            rt = Table(source, rows=True)
            for i, row in enumerate(v):
                rt.names[str(i)] = str(i)
                rt.items[str(i)] = layer(row, source, schema, path + (ck, str(i)), shown + (f"{fmt_key(k)}[{i}]",))
            t.items[ck] = rt
        elif isinstance(v, dict):
            t.items[ck] = layer(v, source, schema, path + (ck,), shown + (fmt_key(k),))
        else:
            t.items[ck] = Leaf(v, source)
    return t


def merge(dst, src):
    """Deep merge `src` over `dst` (in place): keyed tables merge key by key, anything else (leaves,
    arrays of rows) replaces."""
    for k, v in src.items.items():
        cur = dst.items.get(k)
        if isinstance(v, Table) and isinstance(cur, Table) and not v.rows:
            merge(cur, v)
            if not _is_hex(src.names[k]):   # display the key as an author wrote it (not a bare hash)
                dst.names[k] = src.names[k]
        else:
            dst.items[k] = v.copy() if isinstance(v, Table) else Leaf(v.value, v.source)
            dst.names[k] = src.names[k]


def _is_hex(s):
    return len(s) == 8 and all(c in "0123456789abcdefABCDEF" for c in s)


def parse_path(s):
    """A `remove` entry: TOML dotted-key syntax, `Stimulus`, `materials."DefaultLib.hair"`."""
    out, i = [], 0
    while True:
        if i < len(s) and s[i] in "\"'":
            q = s[i]
            e = s.find(q, i + 1)
            if e < 0:
                raise InheritError(f"remove {s!r}: unterminated quote")
            out.append(s[i + 1:e])
            i = e + 1
        else:
            e = s.find(".", i)
            e = len(s) if e < 0 else e
            seg = s[i:e].strip()
            if not seg:
                raise InheritError(f"remove {s!r}: empty key")
            out.append(seg)
            i = e
        if i == len(s):
            return out
        if s[i] != ".":
            raise InheritError(f"remove {s!r}: expected '.' at {i}")
        i += 1


def remove(dst, entry, schema):
    """Delete the inherited key `entry` (a `remove` entry) from `dst`."""
    segs = parse_path(entry)
    t, path = dst, ()
    for n, seg in enumerate(segs):
        ck, disp = schema.canon(path, seg, None)   # a path, no value to check
        if not isinstance(t, Table) or ck not in t.items:
            raise InheritError(f"remove {entry!r}: nothing inherited at {fmt_path(path, disp)}")
        if n == len(segs) - 1:
            why = schema.removable(path + (ck,))
            if why:
                raise InheritError(f"remove {entry!r}: {why}")
            del t.items[ck]
            t.names.pop(ck, None)
        else:
            t, path = t.items[ck], path + (ck,)


def fmt_path(path, last=None):
    parts = [str(p) for p in path] + ([last] if last is not None else [])
    return ".".join(parts)


def fmt_key(k):
    k = str(k)
    if k and all(c.isalnum() or c in "_-" for c in k):
        return k
    return '"' + k.replace("\\", "\\\\").replace('"', '\\"') + '"'


def fmt_value(v):
    if isinstance(v, bool):
        return "true" if v else "false"
    if isinstance(v, str):
        return '"' + v.replace("\\", "\\\\").replace('"', '\\"') + '"'
    if isinstance(v, float):
        return repr(v)
    if isinstance(v, (list, tuple)):
        return "[" + ", ".join(fmt_value(x) for x in v) + "]"
    return str(v)


def dump(t, header=(), describe=None):
    """The resolved table as TOML, each key's layer in a trailing comment; an array of rows as
    `[[header]]` tables (pasteable into an asset that restates the rows). `describe(header,
    table)` may add a comment line under a table's header (e.g. opaque stock rows)."""
    lines = []
    for k, v in t.items.items():
        if isinstance(v, Leaf):
            lines.append(f"{fmt_key(t.name(k))} = {fmt_value(v.value)}".ljust(44) + f"  # {v.source}")
        elif v.rows and not v.items:
            lines.append(f"{fmt_key(t.name(k))} = []".ljust(44) + f"  # {v.source}")
    for k, v in t.items.items():
        if isinstance(v, Table) and (v.items or not v.rows):
            h = header + (fmt_key(t.name(k)),)
            for sub_t in (v.items.values() if v.rows else (v,)):
                if lines:
                    lines.append("")
                hdr = f"[[{'.'.join(h)}]]" if v.rows else f"[{'.'.join(h)}]"
                lines.append(hdr.ljust(44) + f"  # {sub_t.source}")
                extra = describe(h, sub_t) if describe else None
                if extra:
                    lines.append(f"# {extra}")
                sub = dump(sub_t, h, describe)
                if sub:
                    lines.append(sub)
    return "\n".join(lines)


META = ("kind", "inherits", "include", "remove")


def resolve(a, schema, assets, stack=()):
    """The resolved Table of an inheriting asset `a` (an Assets entry): parent, includes, remove,
    own keys. The parent is one of our assets of that name and kind if there is one (and it isn't
    `a` itself), else the stock asset."""
    at = a["_file"]
    if a["_name"] in stack:
        raise InheritError(f"{at}: inherits itself through {' -> '.join(stack)}")
    parent = a.get("inherits")
    if not isinstance(parent, str) or not parent:
        raise InheritError(f"{at}: `inherits` missing: the stock {schema.kind} it overrides "
                           f"(its own name) or derives from")
    ours = assets.find(parent, schema.kind) if parent != a["_name"] else None
    try:
        t = resolve(ours, schema, assets, stack + (a["_name"],)) if ours else schema.stock(parent, a)
    except InheritError as err:
        raise InheritError(f"{at}: inherits {parent}: {err}") from None
    inc = a.get("include", [])
    if not isinstance(inc, list) or not all(isinstance(x, str) for x in inc):
        raise InheritError(f"{at}: `include`: a list of fragment paths (\"rigs/player_gear\")")
    for path in inc:
        f = assets.fragment(path, schema.kind, at)
        try:
            merge(t, layer(content(f, schema), Source(f["_file"]), schema))
        except InheritError as err:
            raise InheritError(f"{f['_file']} (included by {at}): {err}") from None
    rm = a.get("remove", [])
    if not isinstance(rm, list) or not all(isinstance(x, str) for x in rm):
        raise InheritError(f"{at}: `remove`: a list of key paths (\"Stimulus\")")
    try:
        for entry in rm:
            remove(t, entry, schema)
        merge(t, layer(content(a, schema), Source(at), schema))
    except InheritError as err:
        raise InheritError(f"{at}: {err}") from None
    return t


def content(a, schema):
    """An asset's or fragment's content keys (its fields minus kind, inherits, include, remove,
    the kind's meta fields and the loader's)."""
    skip = set(META) | set(getattr(schema, "meta", ())) | {"_name", "_file", "_dir"}
    return {k: v for k, v in a.items() if k not in skip}
