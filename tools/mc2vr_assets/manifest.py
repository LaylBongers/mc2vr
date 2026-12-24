"""assets/manifest.toml: what a .blend can't hold (docs/mod_assets.md "Manifest").

  [package]                    the wad: its one block's path
  [materials.<key>]            engine materials (serialized PgMaterials), explicit or copied from
                               a stock model
  [[asset]]                    one entry per source, dispatched on `kind`:
    kind = "rigid_model"       new rigid model(s) from a .blend (exported to build/assets/<stem>.glb)
                               planned: "stock_patch" (a stock model read from the game's wad by
                               name, modified, repacked under its stock name)
"""
import tomllib
from pathlib import Path

from . import gltf
from .formats import Material, WadReader, hash_of
from .rigid import RigidMesh

# Defaults of an explicit material: the stock values every field but name, flags, textures, shader
# and surface has in the W8's CFC6F101 (diffuse white, specular white, the others 0, identity UVs).
MATERIAL_DEFAULTS = dict(colours=[1.0, 1.0, 1.0, 0.0, 0.0, 0.0, 1.0, 1.0, 1.0, 0.0, 0.0, 0.0],
                         scalars=[0x3F800000] * 4, v40=[0.0] * 4, uv=[0.0, 0.0, 1.0, 1.0, 0.0],
                         flags=0x80, surface="None", textures=[])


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
        self.assets = self.data.get("asset", [])
        for a in self.assets:
            if a.get("kind") not in ASSET_KINDS:
                raise ManifestError(f"{self.path}: asset kind {a.get('kind')!r} unknown "
                                    f"(known: {', '.join(ASSET_KINDS)}; 'stock_patch' is planned)")

    def sources(self):
        """The source files the build depends on (the .blend files)."""
        return [self.dir / a["source"] for a in self.assets if a["kind"] == "rigid_model"]

    def material(self, key, game_data=None):
        """The serialized PgMaterial of [materials.<key>]."""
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
            return found.pack()
        v = {**MATERIAL_DEFAULTS, **e}
        for need in ("name", "shader"):
            if need not in e:
                raise ManifestError(f"[materials.{key}]: `{need}` missing")
        m = Material()
        m.name, m.colours, m.scalars, m.v40, m.uv = hash_of(v["name"]), v["colours"], v["scalars"], v["v40"], v["uv"]
        m.flags, m.textures = v["flags"], [hash_of(t) for t in v["textures"]]
        m.shader, m.surface = hash_of(v["shader"]), hash_of(v["surface"])
        return m.pack()

    def models(self, glb_dir, game_data=None):
        """[(engine model name, RigidMesh, serialized material)] for every asset."""
        out = []
        for a in self.assets:
            out += ASSET_KINDS[a["kind"]](self, a, Path(glb_dir), game_data)
        return out

    def model_names(self):
        return [n for a in self.assets for n, _ in variants(a)]


def variants(a):
    """[(name, uniform scale)]: `variants = {range = [lo, hi], reference = r}` gives names
    name.format(n=n) for n in lo..hi at scale n / r (the source authored at n = r); without
    `variants`, one model at `scale` (default 1)."""
    v = a.get("variants")
    if not v:
        return [(a["name"], float(a.get("scale", 1.0)))]
    lo, hi = v["range"]
    return [(a["name"].format(n=n), n / v["reference"]) for n in range(lo, hi + 1)]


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


ASSET_KINDS = {"rigid_model": rigid_model}
