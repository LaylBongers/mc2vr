"""Model assets: stock models overridden in place, resolved by the inheritance rule (inherit.py) and
re-serialized under their stock name (docs/mod_assets.md "model").

  models/<model>.toml     kind = "model", inherits = "<model>" (its own name: an in-place override)
                          wad = "vz.wad" (optional: where the stock model is read from)
    [materials.<material>]  a stock material (by name or 8 hex digits): its fields, as a
                            rigid_model's (shader, surface, flags, textures, colours, scalars,
                            v40, uv); a field a layer sets replaces the stock one
    [nodes.<name>]          a HIER node: a new key appends a record (parent, offset, rotation;
                            rigs.append_records); stock nodes are listed, not editable

The stock bytes come through byte-identical except the fields a layer above stock sets (the model
must round-trip, checked). `first_person_hidden` added to a material relative to the parent is
only allowed on materials head ranges alone draw (heads.py), else hiding it would cut the body.
"""
from pathlib import Path

from . import heads
from . import rigs
from .formats import (ASSET_CLASS_MODEL, MATERIAL_FLAG_NAMES, Model, WadReader, hash_of,
                      material_flags_names, material_flags_word)
from .inherit import InheritError, Leaf, Schema, Source, Table, resolve
from .templates import round_f32

FIRST_PERSON_HIDDEN = MATERIAL_FLAG_NAMES["first_person_hidden"][1]
NODE_FIELDS = ("parent", "offset", "rotation")


def _numbers(n, ints=False):
    def check(v):
        ok = isinstance(v, list) and len(v) == n and all(
            isinstance(x, int if ints else (int, float)) and not isinstance(x, bool) for x in v)
        if not ok:
            raise ValueError(f"{n} {'integers' if ints else 'numbers'}")
    return check


def _string(v):
    if not isinstance(v, str):
        raise ValueError("a name or 8 hex digits")


def _strings(v):
    if not (isinstance(v, list) and all(isinstance(x, str) for x in v)):
        raise ValueError("a list of names or 8 hex digits")


def _flags(v):
    material_flags_word(v)


# material field -> value check (the fields of formats.Material, as a rigid_model writes them)
MATERIAL_FIELDS = {"shader": _string, "surface": _string, "flags": _flags, "textures": _strings,
                   "colours": _numbers(12), "scalars": _numbers(4, ints=True), "v40": _numbers(4),
                   "uv": _numbers(5)}
NODE_CHECKS = {"parent": _string, "offset": _numbers(3), "rotation": _numbers(3)}


class ModelError(ValueError):
    pass


class ModelSchema(Schema):
    kind = "model"
    meta = ("wad",)

    def __init__(self, game_data, names=None):
        self.game_data = Path(game_data) if game_data else None
        self.names = names or {}
        self._stock = {}

    def canon(self, path, key, value):
        if not path:
            if key not in ("materials", "nodes"):
                raise InheritError(f"unknown key {key!r} (a model: materials, nodes)")
            if value is not None and not isinstance(value, dict):
                raise InheritError(f"{key}: a table")
            return key, key
        if len(path) == 1:
            if value is not None and not isinstance(value, dict):
                raise InheritError(f"{path[0]}.{key}: a table")
            return hash_of(key), key
        if len(path) == 2:
            checks = MATERIAL_FIELDS if path[0] == "materials" else NODE_CHECKS
            if key not in checks:
                raise InheritError(f"{key}: unknown field (known: {', '.join(checks)})")
            if value is not None:
                try:
                    checks[key](value)
                except ValueError as err:
                    raise InheritError(f"{key}: {err}") from None
            return key, key
        raise InheritError(f"{'.'.join(map(str, path))}.{key}: too deep")

    def removable(self, path):
        return "removing a model's materials or nodes (or their fields) isn't built (index remapping)"

    def wad(self, asset):
        return asset.get("wad", "vz.wad")

    def model(self, name, asset):
        """(stock bytes, Model) of the stock model `name`, read through ASET as the engine finds it."""
        if self.game_data is None:
            raise InheritError("a stock model: pass --game-data <GAME_DIR>/data")
        key = (self.wad(asset), name)
        if key not in self._stock:
            w = WadReader(self.game_data / key[0])
            data = w.find_file(name)
            if data is None:
                raise InheritError(f"no model {name} in {key[0]}")
            self._stock[key] = (w, data)
        w, data = self._stock[key]
        return w, data, Model(data)

    def stock(self, name, asset):
        _, _, m = self.model(name, asset)
        src = Source(f"stock {self.wad(asset)}:{name}", stock=True)
        t = Table(src)
        mats = Table(src)
        for x in m.materials:
            if x.name in mats.items:
                continue   # one key per hash; edits apply to every material of it
            mt = Table(src)
            for k, v in (("shader", f"{x.shader:08X}"), ("surface", f"{x.surface:08X}"),
                         ("flags", material_flags_names(x.flags)), ("textures", [f"{h:08X}" for h in x.textures]),
                         ("colours", [round_f32(c) for c in x.colours]), ("scalars", list(x.scalars)),
                         ("v40", [round_f32(c) for c in x.v40]), ("uv", [round_f32(c) for c in x.uv])):
                mt.items[k] = Leaf(v, src)
                mt.names[k] = k
            mats.items[x.name] = mt
            mats.names[x.name] = self.names.get(x.name, f"{x.name:08X}")
        nodes = Table(src)
        world = rigs.rest_world(m.nodes)
        for i, n in enumerate(m.nodes):
            nt = Table(src)
            if n.parent >= 0:
                p = m.nodes[n.parent].hash
                nt.items["parent"] = Leaf(self.names.get(p, f"{p:08X}"), src)
                nt.items["offset"] = Leaf([round(world[i][12 + k] - world[n.parent][12 + k], 4) for k in range(3)], src)
            nt.names = {k: k for k in nt.items}
            nodes.items[n.hash] = nt
            nodes.names[n.hash] = self.names.get(n.hash, f"{n.hash:08X}")
        for k, v in (("materials", mats), ("nodes", nodes)):
            t.items[k] = v
            t.names[k] = k
        return t


def canonical_order(records):
    """New records [(name, spec, where)] in their canonical append order: by name (UTF-8 bytes),
    except that a record parented to another new record comes after it: each step takes the first
    record by name whose parent is a stock node or an already placed record. (A parent cycle: the
    first remaining one, whose parent append_records then doesn't find.)"""
    pending = sorted(records, key=lambda r: r[0].encode())
    new = {hash_of(r[0]) for r in records}
    placed, out = set(), []
    while pending:
        i = next((k for k, r in enumerate(pending)
                  if hash_of(r[1]["parent"]) not in new or hash_of(r[1]["parent"]) in placed), 0)
        r = pending.pop(i)
        out.append(r)
        placed.add(hash_of(r[0]))
    return out


def build(a, schema, assets):
    """(stock bytes, edited bytes) of a model asset (an in-place override of the stock model of its
    name)."""
    at, name = a["_file"], a["_name"]
    if a.get("inherits") != name:
        if a.get("inherits") is None:
            raise ModelError(f"{at}: `inherits` missing: the stock model it overrides (its own name)")
        raise ModelError(f"{at}: inherits {a['inherits']!r}: deriving a new model from another isn't built "
                         f"(docs/mod_assets.md OPEN); to override the stock model, inherits = \"{name}\"")
    try:
        t = resolve(a, schema, assets)
        w, stock, m = schema.model(name, a)
        parent = schema.stock(name, a)
    except InheritError as err:
        raise ModelError(str(err)) from None
    h = hash_of(name)
    entries = [q for nh, *q, cls in w.assets if nh == h and cls == ASSET_CLASS_MODEL]
    if len(entries) != 1 or entries[0][:3] != [0xFFFF] * 3:
        # Our override is Q3-only, as every stock player model is; a model with lower-quality
        # blocks would need the override to mirror them (not built).
        raise ModelError(f"{at}: stock ASET {entries or 'missing'}: only a Q3-only stock model can be "
                         f"overridden for now")
    if m.serialize() != stock:
        raise ModelError(f"{at}: the stock model doesn't round-trip")
    mats = t.get("materials", Table(None))
    head_mats = None
    for mh, mt in mats.items.items():
        where = f"{at} [materials.{mats.name(mh)}]"
        if not mt.source.stock:
            raise ModelError(f"{where}: no such material in the stock model (adding materials isn't built)")
        found = [x for x in m.materials if x.name == mh]
        for field, leaf in mt.items.items():
            if leaf.source.stock:
                continue
            v = leaf.value
            if field == "flags":
                word = material_flags_word(v)
                was = material_flags_word(parent.get("materials").get(mh).get("flags").value)
                if word & FIRST_PERSON_HIDDEN and not was & FIRST_PERSON_HIDDEN:
                    if head_mats is None:
                        sm = Model(stock)
                        _, shared, ranges = heads.suggest(sm)
                        head_mats = {sm.materials[r.material].name for r in ranges if r.cls == "head"} - set(shared)
                    if mh not in head_mats:
                        raise ModelError(f"{where}: first_person_hidden on a material body ranges draw too "
                                         f"(suggest-head): it would cut the body")
            for x in found:
                if field == "flags":
                    x.flags = word
                elif field == "textures":
                    x.textures = [hash_of(s) for s in v]
                elif field in ("shader", "surface"):
                    setattr(x, field, hash_of(v))
                elif field == "scalars":
                    x.scalars = list(v)
                else:
                    setattr(x, field, [float(c) for c in v])
    nodes = t.get("nodes", Table(None))
    records = []
    for nh, nt in nodes.items.items():
        where = f"{at} [nodes.{nodes.name(nh)}]"
        if nt.source.stock:
            if any(not leaf.source.stock for leaf in nt.items.values()):
                raise ModelError(f"{where}: a stock node: moving stock nodes isn't built (docs/mod_assets.md OPEN)")
            continue
        spec = nt.leaves()
        if "parent" not in spec:
            raise ModelError(f"{where}: `parent` missing (a new record: parent, offset, rotation)")
        records.append((nodes.name(nh), spec, where))
    for rname, spec, where in canonical_order(records):
        try:
            rigs.append_records(m, [(rname, spec)])
        except rigs.RigError as err:
            raise ModelError(f"{where}: {err}") from None
    return stock, m.serialize()
