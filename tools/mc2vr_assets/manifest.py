"""assets/manifest.toml: what a .blend can't hold (docs/mod_assets.md "Manifest").

  [package]                    the wad: its one block's path
  [materials.<name>]           engine materials (serialized PgMaterials), explicit or copied from
                               a stock model; the key is the material's engine name (hashed)
  [assets.<name>]              one entry per source, dispatched on `kind`; the key is the model's
                               engine name (hashed), its variants' with their suffix appended:
    kind = "rigid_model"       new rigid model(s) from a .blend (exported to build/assets/<stem>.glb)
    kind = "script"            a Lua script (assets/scripts/<Key>.lua, compiled by tools/luac to
                               build/assets/<key, lowercase>.luac); the key is the module name in
                               any case (hashed folded), so a stock module's name overrides it
                               (docs/mod_scripts.md)
                               planned: "stock_patch" (a stock model read from the game's wad by
                               name, modified, repacked under its stock name)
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


class ManifestError(ValueError):
    pass


class Manifest:
    def __init__(self, path, assets_dir=None):
        self.path = Path(path)
        self.dir = Path(assets_dir) if assets_dir else self.path.parent
        with open(self.path, "rb") as f:
            self.data = tomllib.load(f)
        self.block = self.data.get("package", {}).get("block", "blocks\\MC2VR\\mc2vr_P000_Q3.block")
        self.materials = self.data.get("materials", {})
        assets = self.data.get("assets", {})
        if not isinstance(assets, dict):
            raise ManifestError(f"{self.path}: assets are keyed tables, [assets.<key>]")
        self.assets = []  # file order
        for key, a in assets.items():
            if a.get("kind") not in ASSET_KINDS:
                raise ManifestError(f"{self.path}: [assets.{key}] kind {a.get('kind')!r} unknown "
                                    f"(known: {', '.join(ASSET_KINDS)}; 'stock_patch' is planned)")
            self.assets.append(dict(a, id=key))

    def sources(self):
        """The source files the build depends on (the .blend files; each once, though several
        assets may share one)."""
        return list(dict.fromkeys(self.dir / a["source"] for a in self.assets if a["kind"] == "rigid_model"))

    def scripts(self):
        """[(module name, source path)] of the script assets. The key is the module name as the
        scripts write it (`import "MrxGuiHudReticle"`); the engine hashes it case-folded, and the
        name stored in the file (INFO, the chunk name) is lowercase, as in every stock script."""
        out = []
        for a in self.assets:
            if a["kind"] != "script":
                continue
            if "name" in a:
                raise ManifestError(f"[assets.{a['id']}]: no `name` field: the key is the module name")
            out.append((a["id"].lower(), self.dir / a["source"]))
        return out

    def material(self, key, game_data=None):
        """The serialized PgMaterial of [materials.<key>], named <key> (our own engine name, also
        for a copy of a stock material: a copy needs no stock identity)."""
        if key not in self.materials:
            raise ManifestError(f"{self.path}: no [materials.{key}]")
        e = self.materials[key]
        if "copy_stock" in e:
            if not game_data:
                raise ManifestError(f"[materials.{key}] copies a stock material: pass --game-data <GAME_DIR>/data")
            m = WadReader(Path(game_data) / e.get("wad", "vz.wad")).load_model(e["from_model"])
            want = hash_of(e["copy_stock"])
            found = next((x for x in m.materials if x.name == want), None)
            if found is None:
                raise ManifestError(f"[materials.{key}]: model {e['from_model']} has no material {e['copy_stock']}")
            found.name = hash_of(key)
            return found.pack()
        if "name" in e:
            raise ManifestError(f"[materials.{key}]: no `name` field: the key is the engine name")
        if "shader" not in e:
            raise ManifestError(f"[materials.{key}]: `shader` missing")
        v = {**MATERIAL_DEFAULTS, **e}
        m = Material()
        m.name, m.colours, m.scalars, m.v40, m.uv = hash_of(key), v["colours"], v["scalars"], v["v40"], v["uv"]
        try:
            m.flags = material_flags_word(v["flags"])   # names: formats.MATERIAL_FLAGS
        except ValueError as err:
            raise ManifestError(f"[materials.{key}]: {err}") from None
        m.textures = [hash_of(t) for t in v["textures"]]
        m.shader, m.surface = hash_of(v["shader"]), hash_of(v["surface"])
        return m.pack()

    def models(self, glb_dir, game_data=None):
        """[(engine model name, RigidMesh, serialized material)] for every asset."""
        out = []
        for a in self.assets:
            if a["kind"] in MODEL_KINDS:
                out += MODEL_KINDS[a["kind"]](self, a, Path(glb_dir), game_data)
        return out

    def model_names(self):
        return [n for a in self.assets if a["kind"] in MODEL_KINDS for n, _ in variants(a)]


def variants(a):
    """[(engine model name, uniform scale)]: `variants = {range = [lo, hi], reference = r}`
    gives <key> + suffix.format(n=n) (suffix default "_r{n}") for n in lo..hi at scale n / r
    (the source authored at n = r); without `variants`, one model <key> at `scale` (default 1)."""
    if "name" in a:
        raise ManifestError(f"[assets.{a['id']}]: no `name` field: the key is the engine model name")
    v = a.get("variants")
    if not v:
        return [(a["id"], float(a.get("scale", 1.0)))]
    lo, hi = v["range"]
    suffix = v.get("suffix", "_r{n}")
    return [(a["id"] + suffix.format(n=n), n / v["reference"]) for n in range(lo, hi + 1)]


def rigid_model(man, a, glb_dir, game_data):
    """A .blend's meshes (all mesh objects of its scene, joined) as one rigid model per variant.
    Each Blender material maps to a [materials.*] key; one engine material per model for now."""
    glb = glb_dir / (Path(a["source"]).stem + ".glb")
    if not glb.is_file():
        raise ManifestError(f"{glb} missing: export {a['source']} first (cmake --build build/win32 "
                            f"--target mc2vr_wad, or tools/blender_export_gltf.py)")
    prims = gltf.Glb(glb).primitives()
    if not prims:
        raise ManifestError(f"{glb}: no meshes")
    mmap = a.get("materials", {})
    used = {p.material for p in prims}
    missing = [m for m in used if m not in mmap]
    if missing:
        raise ManifestError(f"{a['source']}: Blender material(s) {missing} not mapped in the manifest's `materials`")
    keys = {mmap[m] for m in used}
    if len(keys) != 1:
        raise ManifestError(f"{a['source']}: {len(keys)} engine materials; one per model for now (docs/mod_assets.md OPEN)")
    material = man.material(keys.pop(), game_data)
    mesh = RigidMesh()
    for p in prims:
        base = len(mesh.verts)
        for pos, uv, n in zip(p.positions, p.uvs, p.normals):
            mesh.verts.append((axes_gltf_to_engine(pos), list(uv), axes_gltf_to_engine(n)))
        mesh.tris += [(base + x, base + y, base + z) for x, y, z in p.triangles]
    return [(name, mesh.scaled(s), material) for name, s in variants(a)]


MODEL_KINDS = {"rigid_model": rigid_model}
ASSET_KINDS = [*MODEL_KINDS, "script"]
