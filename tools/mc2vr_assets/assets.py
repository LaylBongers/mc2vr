"""The asset files: what a .blend can't hold (docs/mod_assets.md "Asset files", the schema).

  assets/package.toml          the package-wide settings: `block`, the wad's one block's path
  assets/<category>/<name>.toml
                               one file per asset; <name> (the file's stem) is its engine name
                               (hashed), a model's variants' with their suffix appended; `kind`
                               says what it is, and each kind lives in its category's directory:
    models/   kind = "rigid_model"   new rigid model(s) from a .blend (exported to
                               build/assets/<stem>.glb)
              kind = "patch_model"   edits to the stock model of that name, read from the game's wad;
                               the edited model is repacked under that name in a block of its own;
                               needs `build --game-data`, skipped without it
    rigs/     kind = "patch_rig"     hardpoint records appended to the named stock models (rigs.py);
                               the file name names the patch only (no engine object of that name)
    templates/ kind = "patch_template" rows added to the stock template whose Name is the file
                               name, in a patched `world` (templates.py); needs --game-data
    scripts/  kind = "script"        a Lua script (compiled by tools/luac to build/assets/<name,
                               lowercase>.luac); the name is the module name in any case (hashed
                               folded), so a stock module's name overrides it (docs/mod_scripts.md)
  [materials.<material>]       (in the asset's file) the model's materials, as the engine's Model
                               carries its own MTRL:
                               rigid_model: each defined in full (a serialized PgMaterial: explicit
                               fields or copied from a stock model) and `blender_material`, the
                               Blender material it is drawn for; the key is its engine name
                               patch_model: edits of the stock model's material of that name or hash
                               (`add_flags`)
Source paths (`source`) are relative to the asset file's directory. Assets are read in category
order (models, rigs, templates, scripts), each category by file name; the package's block holds the
rigid models and scripts in that order, then each patched stock model gets a block of its own (the
patch_models' in file order, then models only patch_rig assets edit, by name), then the patched
`world`.
"""
import tomllib
from pathlib import Path

from . import gltf
from . import heads
from . import rigs
from .formats import (ASSET_CLASS_MODEL, MATERIAL_FLAG_NAMES, Material, Model, WadReader, hash_of,
                      material_flags_word)
from .rigid import RigidMesh

# Defaults of an explicit material: the stock values every field but name, flags, textures, shader
# and surface has in the W8's CFC6F101 (diffuse white, ambient white, the others 0, identity UVs).
# colours = 4 RGB: diffuse, specular, ambient, emissive (PgMaterial +0x00/+0x10/+0x20/+0x30, w = 1;
# uploaded as the pixel shaders' materialData[0..3], scaled by the view entry, SubmitToGPU).
# scalars (raw words) = +0x5c opacity (materialData[5].w), +0x58 specular power ([5].z), +0x50
# reflection weight ([5].x), +0x54 IOR ([5].y; [2].w = its Fresnel base); v40 = materialData[4].
MATERIAL_DEFAULTS = dict(colours=[1.0, 1.0, 1.0, 0.0, 0.0, 0.0, 1.0, 1.0, 1.0, 0.0, 0.0, 0.0],
                         scalars=[0x3F800000] * 4, v40=[0.0] * 4, uv=[0.0, 0.0, 1.0, 1.0, 0.0],
                         flags=["cast_shadow"], surface="None", textures=[])


def axes_gltf_to_engine(p):
    """glTF (+Y up) to engine model axes. Blender's exporter writes glTF (x, y, z) = Blender
    (x, z, -y), and our assets are authored with Blender axes = engine model axes, so
    engine = (x, -z, y): a rotation (winding and normals carry over unchanged)."""
    return [p[0], -p[2], p[1]]


class AssetError(ValueError):
    pass


# category directory -> the kinds its files may have; the order is the build's (rigid models, then
# scripts, in the package's block; then the patched models, a block each)
CATEGORIES = {"models": ("rigid_model", "patch_model"), "rigs": ("patch_rig",),
              "templates": ("patch_template",), "scripts": ("script",)}
PACKAGE_FIELDS = {"block"}
DEFAULT_BLOCK = "blocks\\MC2VR\\mc2vr_P000_Q3.block"


def where(a, sub=None):
    """An asset (or a table in its file) for messages: `models/x.toml` / `models/x.toml [materials.y]`."""
    return f"{a['_file']}" + (f" [{sub}]" if sub else "")


class Assets:
    """The asset files under one directory (default: the repo's assets/)."""

    def __init__(self, root):
        self.dir = Path(root)
        package = self.dir / "package.toml"
        if not package.is_file():
            raise AssetError(f"{package} missing: {self.dir} is not an assets directory")
        self.package = load(package)
        extra = set(self.package) - PACKAGE_FIELDS
        if extra:
            raise AssetError(f"{package}: unknown field(s) {sorted(extra)} (known: {sorted(PACKAGE_FIELDS)})")
        self.block = self.package.get("block", DEFAULT_BLOCK)
        self.assets = []   # category order, each by file name
        seen = {}
        for cat, kinds in CATEGORIES.items():
            for f in sorted((self.dir / cat).glob("*.toml"), key=lambda p: p.name):
                rel = f.relative_to(self.dir).as_posix()
                name = f.stem
                if name in seen:
                    raise AssetError(f"{rel}: the name {name} is taken by {seen[name]} (one engine name, one asset)")
                seen[name] = rel
                a = load(f)
                for k in ("name", "id"):
                    if k in a:
                        raise AssetError(f"{rel}: no `{k}` field: the file name is the engine name")
                if a.get("kind") not in kinds:
                    raise AssetError(f"{rel}: kind {a.get('kind')!r}: {cat}/ holds "
                                     f"{' / '.join(repr(k) for k in kinds)} (kinds: {', '.join(ASSET_KINDS)})")
                self.assets.append(dict(a, id=name, _file=rel, _dir=f.parent))

    def files(self):
        """Every file the asset set is read from (package.toml and the asset files)."""
        return [self.dir / "package.toml"] + [self.dir / a["_file"] for a in self.assets]

    def sources(self):
        """The source files the build depends on (the .blend files; each once, though several
        assets may share one)."""
        return list(dict.fromkeys(a["_dir"] / a["source"] for a in self.assets if a["kind"] == "rigid_model"))

    def scripts(self):
        """[(module name, source path)] of the script assets. The file name is the module name as
        the scripts write it (`import "MrxGuiHudReticle"`); the engine hashes it case-folded, and
        the name stored in the file (INFO, the chunk name) is lowercase, as in every stock script."""
        return [(a["id"].lower(), a["_dir"] / a["source"]) for a in self.assets if a["kind"] == "script"]

    def models(self, glb_dir, game_data=None):
        """[(engine model name, RigidMesh, serialized material)] for every asset."""
        out = []
        for a in self.assets:
            if a["kind"] in MODEL_KINDS:
                out += MODEL_KINDS[a["kind"]](self, a, Path(glb_dir), game_data)
        return out

    def model_names(self):
        return [n for a in self.assets if a["kind"] in MODEL_KINDS for n, _ in variants(a)]

    def patch_models(self):
        """The patch_model assets (by file name)."""
        return [a for a in self.assets if a["kind"] == "patch_model"]

    def rig_patches(self):
        """The patch_rig assets (by file name)."""
        return [a for a in self.assets if a["kind"] == "patch_rig"]

    def template_patches(self):
        """The patch_template assets (by file name)."""
        return [a for a in self.assets if a["kind"] == "patch_template"]

    def stock_model_patches(self):
        """[(stock model name, patch_model asset | None, [(rig asset, [(record, spec)])])]: every
        stock model the assets edit, the patch_models' in file order, then the models only rig
        patches edit, by name. A model is patched once, with all its edits."""
        rig_edits = {}
        for r in self.rig_patches():
            try:
                records = rigs.parse(r)
            except rigs.RigError as err:
                raise AssetError(f"{where(r)}: {err}") from None
            for m in r["models"]:
                rig_edits.setdefault(m, []).append((r, records))
        out, seen = [], set()
        for p in self.patch_models():
            out.append((p["id"], p, rig_edits.get(p["id"], [])))
            seen.add(p["id"])
        for m in sorted(set(rig_edits) - seen):
            out.append((m, None, rig_edits[m]))
        return out

    def patch_model_block(self, name):
        """A patched model's own block, next to the package's: one model per block, as the stock
        player models (vz.wad blocks\\VZ\\pmc_hum_*_P000_Q3.block), so one costume's override
        doesn't make the others resident."""
        return self.block.rsplit("\\", 1)[0] + f"\\{name}_P000_Q3.block"


def load(path):
    try:
        with open(path, "rb") as f:
            return tomllib.load(f)
    except tomllib.TOMLDecodeError as err:
        raise AssetError(f"{path}: {err}") from None


def variants(a):
    """[(engine model name, uniform scale)]: `variants = {range = [lo, hi], reference = r}`
    gives <name> + suffix.format(n=n) (suffix default "_r{n}") for n in lo..hi at scale n / r
    (the source authored at n = r); without `variants`, one model <name> at `scale` (default 1)."""
    v = a.get("variants")
    if not v:
        return [(a["id"], float(a.get("scale", 1.0)))]
    lo, hi = v["range"]
    suffix = v.get("suffix", "_r{n}")
    return [(a["id"] + suffix.format(n=n), n / v["reference"]) for n in range(lo, hi + 1)]


def material(key, e, game_data=None):
    """The serialized PgMaterial of a rigid_model's [materials.<key>], named <key>
    (our own engine name, also for a copy of a stock material: a copy needs no stock identity)."""
    e = {k: v for k, v in e.items() if k != "blender_material"}
    if "copy_stock" in e:
        if not game_data:
            raise AssetError(f"material {key} copies a stock material: pass --game-data <GAME_DIR>/data")
        m = WadReader(Path(game_data) / e.get("wad", "vz.wad")).load_model(e["from_model"])
        want = hash_of(e["copy_stock"])
        found = next((x for x in m.materials if x.name == want), None)
        if found is None:
            raise AssetError(f"material {key}: model {e['from_model']} has no material {e['copy_stock']}")
        found.name = hash_of(key)
        return found.pack()
    if "name" in e:
        raise AssetError(f"material {key}: no `name` field: the key is the engine name")
    if "shader" not in e:
        raise AssetError(f"material {key}: `shader` missing")
    unknown = set(e) - set(MATERIAL_DEFAULTS) - {"shader"}
    if unknown:
        raise AssetError(f"material {key}: unknown field(s) {sorted(unknown)}")
    v = {**MATERIAL_DEFAULTS, **e}
    m = Material()
    m.name, m.colours, m.scalars, m.v40, m.uv = hash_of(key), v["colours"], v["scalars"], v["v40"], v["uv"]
    try:
        m.flags = material_flags_word(v["flags"])   # names: formats.MATERIAL_FLAGS
    except ValueError as err:
        raise AssetError(f"material {key}: {err}") from None
    m.textures = [hash_of(t) for t in v["textures"]]
    m.shader, m.surface = hash_of(v["shader"]), hash_of(v["surface"])
    return m.pack()


def rigid_model(man, a, glb_dir, game_data):
    """A .blend's meshes (all mesh objects of its scene, joined) as one rigid model per variant.
    Each Blender material is drawn with the asset's material naming it in `blender_material`; one
    engine material per model for now."""
    glb = glb_dir / (Path(a["source"]).stem + ".glb")
    if not glb.is_file():
        raise AssetError(f"{glb} missing: export {a['source']} first (cmake --build build/win32 "
                         f"--target mc2vr_wad, or tools/blender_export_gltf.py)")
    prims = gltf.Glb(glb).primitives()
    if not prims:
        raise AssetError(f"{glb}: no meshes")
    mats = a.get("materials", {})
    by_blender = {}
    for key, e in mats.items():
        if "blender_material" not in e:
            raise AssetError(f"{where(a, 'materials.' + key)}: `blender_material` missing")
        by_blender[e["blender_material"]] = key
    used = {p.material for p in prims}
    missing = [m for m in used if m not in by_blender]
    if missing:
        raise AssetError(f"{where(a)}: {a['source']}: Blender material(s) {missing} not drawn by any of "
                         f"its [materials.*] (`blender_material`)")
    keys = {by_blender[m] for m in used}
    if len(keys) != 1:
        raise AssetError(f"{where(a)}: {a['source']}: {len(keys)} engine materials; one per model for now (docs/mod_assets.md OPEN)")
    key = keys.pop()
    try:
        material_bytes = material(key, mats[key], game_data)
    except AssetError as err:
        raise AssetError(f"{where(a)}: {err}") from None
    mesh = RigidMesh()
    for p in prims:
        base = len(mesh.verts)
        for pos, uv, n in zip(p.positions, p.uvs, p.normals):
            mesh.verts.append((axes_gltf_to_engine(pos), list(uv), axes_gltf_to_engine(n)))
        mesh.tris += [(base + x, base + y, base + z) for x, y, z in p.triangles]
    return [(name, mesh.scaled(s), material_bytes) for name, s in variants(a)]


PATCH_MODEL_FIELDS = {"kind", "id", "_file", "_dir", "wad", "materials"}
PATCH_MATERIAL_FIELDS = {"add_flags"}
FIRST_PERSON_HIDDEN = MATERIAL_FLAG_NAMES["first_person_hidden"][1]


def patch_model(a, game_data, rig_edits=()):
    """(stock bytes, edited bytes) of a patch_model asset: the stock Model named by the file name, read
    from <game_data>/<wad> (default vz.wad) through ASET as the engine finds it, with the edits
    applied; everything else re-serializes byte-identical.

    [materials] <material> = {add_flags = [...]}: flags (formats.MATERIAL_FLAGS
    names) added to the stock material of that name or hash. `first_person_hidden` is authored per
    model (`suggest-head <wad> <model>` proposes the list) and only on materials drawn by head
    ranges alone (heads.py), else hiding it would cut the body."""
    key = a["id"]
    extra = set(a) - PATCH_MODEL_FIELDS
    if extra:
        raise AssetError(f"{where(a)}: unknown field(s) {sorted(extra)} (patch_model: wad, materials)")
    edits = a.get("materials", {})
    if not edits and not rig_edits:
        raise AssetError(f"{where(a)}: no [materials] edits")
    wads = {a.get("wad", "vz.wad")} | {r.get("wad", "vz.wad") for r, _ in rig_edits}
    if len(wads) != 1:
        raise AssetError(f"{where(a)}: its patches read it from different wads {sorted(wads)}")
    w = WadReader(Path(game_data) / wads.pop())
    h = hash_of(key)
    entries = [q for nh, *q, cls in w.assets if nh == h and cls == ASSET_CLASS_MODEL]
    if len(entries) != 1 or entries[0][:3] != [0xFFFF] * 3:
        # Our override is Q3-only, as every stock player model is; a model with lower-quality
        # blocks would need the override to mirror them (not built).
        raise AssetError(f"{where(a)}: stock ASET {entries or 'missing'}: only a Q3-only "
                         f"stock model can be edited for now")
    stock = w.find_file(key)
    m = Model(stock)
    if m.serialize() != stock:
        raise AssetError(f"{where(a)}: the stock model doesn't round-trip")
    head_mats = None
    for name, e in edits.items():
        at = f"{where(a, 'materials')} {name}"
        if not isinstance(e, dict) or set(e) - PATCH_MATERIAL_FIELDS or not e:
            raise AssetError(f"{at}: a table of {sorted(PATCH_MATERIAL_FIELDS)}")
        found = [x for x in m.materials if x.name == hash_of(name)]
        if not found:
            raise AssetError(f"{at}: no such material in the stock model")
        try:
            add = material_flags_word(e["add_flags"])
        except ValueError as err:
            raise AssetError(f"{at}: {err}") from None
        if add & FIRST_PERSON_HIDDEN:
            if head_mats is None:
                _, shared, ranges = heads.suggest(m)
                head_mats = {m.materials[r.material].name for r in ranges if r.cls == "head"} - set(shared)
            if hash_of(name) not in head_mats:
                raise AssetError(f"{at}: first_person_hidden on a material body ranges draw "
                                 f"too (suggest-head): it would cut the body")
        mask = 0
        for f in e["add_flags"]:
            mask |= MATERIAL_FLAG_NAMES[f][0] if isinstance(f, str) else f
        for x in found:
            if x.flags & mask:   # a field already set (an enum value would be OR'd into garbage)
                raise AssetError(f"{at}: the stock material already sets {x.flags & mask:#x}")
            x.flags |= add
    for r, records in rig_edits:
        try:
            rigs.append_records(m, records)
        except rigs.RigError as err:
            raise AssetError(f"{where(r)}: model {key}: {err}") from None
    return stock, m.serialize()


MODEL_KINDS = {"rigid_model": rigid_model}
ASSET_KINDS = [*MODEL_KINDS, "patch_model", "patch_rig", "patch_template", "script"]
