"""Build the mod's own wad, `mc2vr.wad`, from assets/ (docs/mod_assets.md).

Usage (python3 -I tools/mc2vr_assets <command>):
  build [-o build/data/mc2vr.wad]       read assets/manifest.toml and the exported build/assets/*.glb
                                        (step A: tools/blender_export_gltf.py), write each model to
                                        build/assets/<name>.model and pack the wad
  sources                               the source files the manifest names (for CMake's DEPENDS)
  list                                  the models the manifest builds, with their name hashes
  verify <wad>                          read a wad back (ours or stock): header, INDX, ASET, blocks,
                                        every UCFX CSUM, our models' geometry
  roundtrip <wad> <block-regex>         re-serialize every Model of the matching blocks through the
                                        data model; byte compare (validates the format code)
  materials <wad> <model>               a stock model's materials as manifest entries (by name or
                                        hex hash, e.g. vz.wad 9C318A56)

Formats: docs/reverse_engineering/asset_pipeline.md, wad_format.md, tdb_format.md (UCFX).
"""
import argparse
import re
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
from mc2vr_assets.formats import (ASSET_CLASS_MODEL, PTHS_TRAILER, SECTOR, TYPE_MODEL, TYPE_SALTS,  # noqa: E402
                                  Model, WadReader, block_files, material_flags_names, name_hash, roundtrip,
                                  ucfx_read, wad_write)
from mc2vr_assets.manifest import Manifest, ManifestError  # noqa: E402
from mc2vr_assets.rigid import build_model, check_geometry  # noqa: E402

REPO = Path(__file__).resolve().parent.parent.parent


def write_atomic(path, data):
    path.parent.mkdir(parents=True, exist_ok=True)
    tmp = path.with_name(path.name + ".tmp")
    tmp.write_bytes(data)
    tmp.replace(path)


def cmd_build(a):
    man = Manifest(a.manifest)
    files, assets = [], []
    for name, mesh, material in man.models(a.glb_dir, a.game_data):
        h, m = build_model(name, mesh, material)
        data = m.serialize()
        write_atomic(Path(a.model_dir) / f"{name}.model", data)
        files.append((h, TYPE_MODEL, data))
        assets.append((h, (0xFFFF, 0xFFFF, 0xFFFF, 0), ASSET_CLASS_MODEL))
    if len({h for h, _, _ in files}) != len(files):
        raise ManifestError("two models share a name hash")
    wad = wad_write([(man.block, 0, files)], assets)
    write_atomic(Path(a.out), wad)
    print(f"wrote {a.out} ({len(wad)} B, {len(files)} models; per-model files in {a.model_dir})")


def cmd_verify(path, quiet=False, manifest=None):
    names = {}
    if manifest and Path(manifest).is_file():
        names = {name_hash(n.encode()): n for n in Manifest(manifest).model_names()}
    w = WadReader(path)
    print(f"{path}: chunks {w.chunks}")
    print(f"  salts {'= stock' if w.salts == TYPE_SALTS else 'DIFFER from stock'}, "
          f"PTHS trailer {'= stock' if w.trailer == PTHS_TRAILER else repr(w.trailer[:20])}")
    max_files, blocks = 0, {}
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
                if nh in names and not quiet:
                    print(f"    {nh:08X} {names[nh]}: {len(f)} B, {check_geometry(m)}")
    assert w.chunks["CSUM"][1] >= max_files
    for h, q0, q1, q2, q3, cls in w.assets:
        assert q3 in blocks and any(nh == h for nh, _, _ in blocks[q3]), f"ASET {h:08X} not in block {q3}"
    print(f"  ASET {len(w.assets)} entries, all resolve to their Q3 block")


def cmd_materials(wad, model):
    m = WadReader(wad).load_model(model)
    for x in m.materials:
        tex = ", ".join(f'"{t:08X}"' for t in x.textures)
        flags = ", ".join(f'"{f}"' if isinstance(f, str) else f"{f:#x}"
                          for f in material_flags_names(x.flags))
        flags = f"[{flags}]"
        print(f'[materials.my_material]   # the key is the engine name: rename; stock material {x.name:08X} of model {model}\n'
              f'shader = "{x.shader:08X}"\nsurface = "{x.surface:08X}"\nflags = {flags}\n'
              f'textures = [{tex}]\ncolours = {x.colours}\nscalars = {[hex(s) for s in x.scalars]}\n'
              f'v40 = {x.v40}\nuv = {x.uv}\n# or: copy_stock = "{x.name:08X}", from_model = "{model}"\n'.replace("'", ""))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--manifest", default=str(REPO / "assets/manifest.toml"))
    sub = ap.add_subparsers(dest="cmd", required=True)
    b = sub.add_parser("build")
    b.add_argument("-o", "--out", default=str(REPO / "build/data/mc2vr.wad"))
    b.add_argument("--glb-dir", default=str(REPO / "build/assets"))
    b.add_argument("--model-dir", default=str(REPO / "build/assets"))
    b.add_argument("--game-data", help="<GAME_DIR>/data: only for materials copied from stock models")
    sub.add_parser("sources")
    sub.add_parser("list")
    v = sub.add_parser("verify")
    v.add_argument("wad")
    v.add_argument("-q", "--quiet", action="store_true")
    r = sub.add_parser("roundtrip")
    r.add_argument("wad")
    r.add_argument("regex")
    mt = sub.add_parser("materials")
    mt.add_argument("wad")
    mt.add_argument("model")
    a = ap.parse_args()
    try:
        if a.cmd == "build":
            cmd_build(a)
        elif a.cmd == "sources":
            for s in Manifest(a.manifest).sources():
                print(s.resolve())
        elif a.cmd == "list":
            for n in Manifest(a.manifest).model_names():
                print(f"{name_hash(n.encode()):08X} {n}")
        elif a.cmd == "verify":
            cmd_verify(a.wad, a.quiet, a.manifest)
        elif a.cmd == "roundtrip":
            n, same = roundtrip(a.wad, a.regex)
            print(f"{n} models, {same} byte-identical")
            sys.exit(0 if n == same else 1)
        elif a.cmd == "materials":
            cmd_materials(a.wad, a.model)
    except (ManifestError, KeyError, OSError) as e:
        sys.exit(f"mc2vr_assets: error: {e}")


if __name__ == "__main__":
    main()
