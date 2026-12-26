"""The asset files: what a .blend can't hold (docs/mod_assets.md "Asset files", the schema).

  assets/package.toml          the package-wide settings: `block`, the wad's one block's path
  assets/<category>/<name>.toml
                               one file per asset; <name> (the file's stem) is its engine name
                               (hashed), a model's variants' with their suffix appended; `kind`
                               says what it is, and each kind lives in its category's directory:
    models/   kind = "rigid_model"   new rigid model(s) from a .blend (exported to
                               build/assets/<stem>.glb)
              kind = "model"         the stock model of that name overridden (models.py), resolved
                               by inheritance (inherit.py); repacked under that name in a block of
                               its own; needs `build --game-data`, skipped without it
    rigs/     kind = "model_fragment"  keys models include (`include = ["rigs/<name>"]`): not an
                               asset itself (no engine name); kind = "template_fragment" likewise
                               for templates. Fragments may live in any category directory: the
                               kind alone decides what they merge into (their schema)
    templates/ kind = "template"     a stock template overridden (or one derived from it), whose
                               Name is the file name, in a patched `world` (templates.py); needs
                               --game-data
    scripts/  kind = "script"        a Lua script (compiled by tools/luac to build/assets/<name,
                               lowercase>.luac); the name is the module name in any case (hashed
                               folded), so a stock module's name overrides it (docs/mod_scripts.md)
  [materials.<material>]       (rigid_model) the model's materials, each defined in full (a
                               serialized PgMaterial: explicit fields or copied from a stock model)
                               and `blender_material`, the Blender material it is drawn for; the key
                               is its engine name
Source paths (`source`) are relative to the asset file's directory. Assets are read in category
order (models, rigs, templates, scripts), each category by file name; the package's block holds the
rigid models and scripts in that order, then each overridden stock model gets a block of its own
(in file order), then the patched `world`.
"""
import tomllib
from pathlib import Path

from . import gltf
from .formats import Material, WadReader, hash_of, material_flags_word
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
# scripts, in the package's block; then the overridden models, a block each)
# (fragments, FRAGMENT_KINDS, are accepted in every category directory)
CATEGORIES = {"models": ("rigid_model", "model"), "rigs": (), "templates": ("template",), "scripts": ("script",)}
# fragment kind -> the inheriting kind it merges into (its schema): typed, so a fragment file is
# understood on its own (an editor opens the right editor even for an empty one)
FRAGMENT_KINDS = {"model_fragment": "model", "template_fragment": "template"}
# fields only inheriting kinds have; `id` only a derived template
INHERIT_FIELDS = ("inherits", "include", "remove")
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
        self.assets = []      # category order, each by file name
        self.fragments = {}   # "rigs/player_gear" -> fragment
        seen = {}
        for cat, kinds in CATEGORIES.items():
            kinds = (*kinds, *FRAGMENT_KINDS)
            for f in sorted((self.dir / cat).glob("*.toml"), key=lambda p: p.name):
                rel = f.relative_to(self.dir).as_posix()
                name = f.stem
                a = load(f)
                kind = a.get("kind")
                if kind not in kinds:
                    raise AssetError(f"{rel}: kind {kind!r}: {cat}/ holds "
                                     f"{' / '.join(repr(k) for k in kinds)} (kinds: {', '.join(ASSET_KINDS)})")
                if "name" in a or ("id" in a and kind != "template"):
                    raise AssetError(f"{rel}: no `{'name' if 'name' in a else 'id'}` field: the file name is the engine name")
                if kind in FRAGMENT_KINDS:
                    bad = [k for k in (*INHERIT_FIELDS, "id", "wad") if k in a]
                    if bad:
                        raise AssetError(f"{rel}: a fragment has no {', '.join(f'`{k}`' for k in bad)} "
                                         f"(its includer's)")
                    self.fragments[f"{cat}/{name}"] = dict(a, _name=f"{cat}/{name}", _file=rel, _dir=f.parent)
                    continue
                if kind not in ("model", "template"):
                    bad = [k for k in INHERIT_FIELDS if k in a]
                    if bad:
                        raise AssetError(f"{rel}: {kind} doesn't inherit (no {', '.join(f'`{k}`' for k in bad)})")
                if name in seen:
                    raise AssetError(f"{rel}: the name {name} is taken by {seen[name]} (one engine name, one asset)")
                seen[name] = rel
                self.assets.append(dict(a, _name=name, _file=rel, _dir=f.parent))

    def files(self):
        """Every file the asset set is read from (package.toml and the asset files)."""
        return [self.dir / "package.toml"] + [self.dir / a["_file"] for a in self.assets] + \
            [self.dir / f["_file"] for f in self.fragments.values()]

    def sources(self):
        """The source files the build depends on (the .blend files; each once, though several
        assets may share one)."""
        return list(dict.fromkeys(a["_dir"] / a["source"] for a in self.assets if a["kind"] == "rigid_model"))

    def scripts(self):
        """[(module name, source path)] of the script assets. The file name is the module name as
        the scripts write it (`import "MrxGuiHudReticle"`); the engine hashes it case-folded, and
        the name stored in the file (INFO, the chunk name) is lowercase, as in every stock script."""
        return [(a["_name"].lower(), a["_dir"] / a["source"]) for a in self.assets if a["kind"] == "script"]

    def models(self, glb_dir, game_data=None):
        """[(engine model name, RigidMesh, serialized material)] for every asset."""
        out = []
        for a in self.assets:
            if a["kind"] in MODEL_KINDS:
                out += MODEL_KINDS[a["kind"]](self, a, Path(glb_dir), game_data)
        return out

    def model_names(self):
        return [n for a in self.assets if a["kind"] in MODEL_KINDS for n, _ in variants(a)]

    def overrides(self):
        """The model assets (stock models overridden), by file name."""
        return [a for a in self.assets if a["kind"] == "model"]

    def templates(self):
        """The template assets, by file name."""
        return [a for a in self.assets if a["kind"] == "template"]

    def find(self, name, kind):
        """Our asset of that engine name and kind, or None."""
        return next((a for a in self.assets if a["_name"] == name and a["kind"] == kind), None)

    def fragment(self, path, kind, at):
        """The fragment `include = ["<dir>/<name>"]` names, for an asset of `kind`."""
        path = path[:-5] if path.endswith(".toml") else path
        f = self.fragments.get(path)
        if f is None:
            raise AssetError(f"{at}: include {path!r}: no fragment {path}.toml")
        if FRAGMENT_KINDS[f["kind"]] != kind:
            raise AssetError(f"{at}: include {path!r}: a {f['kind']}, not a {kind}_fragment")
        return f

    def included_by(self, path):
        """The assets whose `include` names the fragment `path` ("rigs/player_gear"), by file name."""
        norm = lambda p: p[:-5] if p.endswith(".toml") else p   # noqa: E731
        return [a for a in self.assets if any(norm(p) == path for p in a.get("include", []) if isinstance(p, str))]

    def check_fragments(self, game_data=None):
        """Every fragment validated on its own against its target kind's schema (key structure,
        field names and value types; a template_fragment's components and fields against the stock
        world's schema only with game data, else its table structure)."""
        from .inherit import InheritError, Source, content, layer
        from .models import ModelSchema
        tschema = None
        for f in self.fragments.values():
            target = FRAGMENT_KINDS[f["kind"]]
            if target == "model":
                schema = ModelSchema(None)
            elif game_data:
                if tschema is None:
                    from .templates import TemplateSchema, World, stock_world
                    tschema = TemplateSchema(World(stock_world(game_data)))
                schema = tschema
            else:
                for k, v in content(f, ()).items():
                    if not (isinstance(v, dict) or isinstance(v, list) and all(isinstance(x, dict) for x in v)):
                        raise AssetError(f"{f['_file']}: {k}: a component table ([{k}]) or an array of rows ([[{k}]])")
                continue
            try:
                layer(content(f, schema), Source(f["_file"]), schema)
            except InheritError as err:
                raise AssetError(f"{f['_file']}: {err}") from None

    def override_block(self, name):
        """An overridden stock model's (or the world's) own block, next to the package's: one model
        per block, as the stock player models (vz.wad blocks\\VZ\\pmc_hum_*_P000_Q3.block), so one
        costume's override doesn't make the others resident."""
        return self.block.rsplit("\\", 1)[0] + f"\\{name}_P000_Q3.block"


def load(path):
    """An asset file's TOML, every table's keys sorted (by code point = UTF-8 bytes, as the C++
    port's toml++): key order in a file carries no meaning (ordered data is an array), so nothing
    downstream may depend on it (docs/mod_assets.md "Inheritance")."""
    try:
        with open(path, "rb") as f:
            return sort_keys(tomllib.load(f))
    except tomllib.TOMLDecodeError as err:
        raise AssetError(f"{path}: {err}") from None


def sort_keys(v):
    if isinstance(v, dict):
        return {k: sort_keys(v[k]) for k in sorted(v)}
    if isinstance(v, list):
        return [sort_keys(x) for x in v]
    return v


def variants(a):
    """[(engine model name, uniform scale)]: `variants = {range = [lo, hi], reference = r}`
    gives <name> + suffix.format(n=n) (suffix default "_r{n}") for n in lo..hi at scale n / r
    (the source authored at n = r); without `variants`, one model <name> at `scale` (default 1)."""
    v = a.get("variants")
    if not v:
        return [(a["_name"], float(a.get("scale", 1.0)))]
    lo, hi = v["range"]
    suffix = v.get("suffix", "_r{n}")
    return [(a["_name"] + suffix.format(n=n), n / v["reference"]) for n in range(lo, hi + 1)]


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


MODEL_KINDS = {"rigid_model": rigid_model}
ASSET_KINDS = [*MODEL_KINDS, "model", "template", *FRAGMENT_KINDS, "script"]
