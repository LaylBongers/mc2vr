"""Build the mod's own wad, `mc2vr.wad`, from assets/ (docs/mod_assets.md).

Usage (python3 -I tools/mc2vr_assets [--assets <dir>] <command>); --assets: the asset files'
directory (package.toml, {models,scripts}/<name>.toml), default the repo's assets/:
  build [-o build/data/mc2vr.wad] [--game-data <GAME_DIR>/data]
                                        read the asset files and the exported build/assets/*.glb
                                        (step A: tools/blender_export_gltf.py), write each model to
                                        build/assets/<name>.model and pack the wad; the patch_models
                                        only with --game-data (skipped without: the wad stays
                                        game-data-free)
  sources                               the .blend sources the asset files name (for CMake's DEPENDS)
  script-sources                        the script assets as "<module>|<source>" lines (for CMake)
  check-scripts --game-data <dir> --luac <mc2vr_luac.exe>
                                        each script with its VR regions stripped, compiled, against
                                        the stock module in vz.wad (needs Wine); exit 1 on a mismatch
  list                                  the models the asset files build, with their name hashes
  verify <wad>                          read a wad back (ours or stock): header, INDX, ASET, blocks,
                                        every UCFX CSUM, our models' geometry
  roundtrip <wad> <block-regex>         re-serialize every Model of the matching blocks through the
                                        data model; byte compare (validates the format code)
  materials <wad> <model>               a stock model's materials as [materials.<name>] tables of a
                                        rigid_model's file (by name or hex hash, e.g. vz.wad 9C318A56)
  suggest-head <wad> <model>...         a character model's draw ranges classified head / seam / body
                                        by vertex weights, the materials shared by head and body, and
                                        models/<model>.toml (patch_model) hiding the head-only ones
                                        (heads.py)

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
from mc2vr_assets.heads import report as head_report  # noqa: E402
from mc2vr_assets.assets import AssetError, Assets, patch_model  # noqa: E402
from mc2vr_assets.rigid import build_model, check_geometry  # noqa: E402
from mc2vr_assets.templates import ASSET_CLASS_TDB, TYPE_TDB, WORLD, TemplateError, patch_world  # noqa: E402
from mc2vr_assets.scripts import (ASSET_CLASS_SCRIPT, TYPE_SCRIPT, ScriptError, has_vr,  # noqa: E402
                                  read_script_file, script_file, strip_vr)

REPO = Path(__file__).resolve().parent.parent.parent


def write_atomic(path, data):
    path.parent.mkdir(parents=True, exist_ok=True)
    tmp = path.with_name(path.name + ".tmp")
    tmp.write_bytes(data)
    tmp.replace(path)


def cmd_build(a):
    man = Assets(a.assets)
    files, assets = [], []
    for name, mesh, material in man.models(a.glb_dir, a.game_data):
        h, m = build_model(name, mesh, material)
        data = m.serialize()
        write_atomic(Path(a.model_dir) / f"{name}.model", data)
        files.append((h, TYPE_MODEL, data))
        assets.append((h, (0xFFFF, 0xFFFF, 0xFFFF, 0), ASSET_CLASS_MODEL))
    n_models = len(files)
    for name, _ in man.scripts():
        chunk = Path(a.script_dir) / f"{name}.luac"
        if not chunk.is_file():
            raise AssetError(f"{chunk} missing: compile the script first (cmake --build build/win32 --target mc2vr_wad)")
        h = name_hash(name.encode())
        files.append((h, TYPE_SCRIPT, script_file(name, chunk.read_bytes())))
        assets.append((h, (0xFFFF, 0xFFFF, 0xFFFF, 0), ASSET_CLASS_SCRIPT))
    blocks = [(man.block, 0, files)]
    # Patched stock models (patch_model edits and patch_rig records, merged per model): each in
    # a block of its own (Assets.patch_model_block), Q3 only, as the stock player models are
    # (their ASET entries: Q3 only, class 19).
    patches = man.stock_model_patches()
    templates = man.template_patches()
    if (patches or templates) and not a.game_data:
        print(f"mc2vr_assets: {len(patches)} patched stock model(s) and {len(templates)} patch_template(es) "
              f"skipped (no --game-data; CMake: -DMC2VR_GAME_DATA=<GAME_DIR>/data, docs/mod_assets.md)")
        patches, templates = [], []
    for name, p, rig_edits in patches:
        if p is None:   # edited by patch_rig assets only
            p = {"kind": "patch_model", "id": name, "_file": rig_edits[0][0]["_file"], "_dir": rig_edits[0][0]["_dir"]}
        _, data = patch_model(p, a.game_data, rig_edits)
        write_atomic(Path(a.model_dir) / f"{name}.model", data)
        h = name_hash(name.encode())
        assets.append((h, (0xFFFF, 0xFFFF, 0xFFFF, len(blocks)), ASSET_CLASS_MODEL))
        blocks.append((man.patch_model_block(name), 0, [(h, TYPE_MODEL, data)]))
    # The template database: the stock `world` with the template_patches' rows, overriding the
    # stock one whole (its own block, Q3 only, class 17 as stock; docs/reverse_engineering/tdb_format.md).
    if templates:
        stock_world = WadReader(Path(a.game_data) / "vz.wad").find_file("world", TYPE_TDB)
        if stock_world is None:
            raise AssetError("no `world` TDB in vz.wad")
        try:
            world = patch_world(stock_world, templates)
        except TemplateError as err:
            raise AssetError(str(err)) from None
        write_atomic(Path(a.model_dir) / "world.tdb", world)
        assets.append((WORLD, (0xFFFF, 0xFFFF, 0xFFFF, len(blocks)), ASSET_CLASS_TDB))
        blocks.append((man.patch_model_block("world"), 0, [(WORLD, TYPE_TDB, world)]))
    keys = [(h, t) for _, _, fs in blocks for h, t, _ in fs]
    if len(set(keys)) != len(keys):
        raise AssetError("two assets of one type share a name hash")
    wad = wad_write(blocks, assets)
    write_atomic(Path(a.out), wad)
    print(f"wrote {a.out} ({len(wad)} B, {n_models} models, {len(files) - n_models} scripts, "
          f"{len(patches)} patched stock models, {'a patched world' if templates else 'no world'}; "
          f"per-model files in {a.model_dir})")


def cmd_check_scripts(a):
    """Stripped of their VR regions, our scripts compile to the stock modules (code, constants,
    prototype shape, local and upvalue names; not line numbers: the sources are formatted for
    reading), and the INFO/DEPS we generate equal the stock file's."""
    import os
    import subprocess
    import tempfile
    import lua_dis
    wad = WadReader(Path(a.game_data) / "vz.wad")
    failed = 0
    with tempfile.TemporaryDirectory() as tmp:
        for name, src in Assets(a.assets).scripts():
            text = src.read_text(encoding="latin-1")
            stripped = Path(tmp) / f"{name}.lua"
            stripped.write_text(strip_vr(text, src), encoding="latin-1")
            out = Path(tmp) / f"{name}.luac"
            env = dict(os.environ, WINEDEBUG="-all")
            r = subprocess.run(["wine", a.luac, str(stripped), str(out), name], env=env,
                               capture_output=True, text=True)
            if r.returncode != 0:
                print(f"{name}: compile failed: {r.stderr.strip()}")
                failed += 1
                continue
            stock_file = wad.find_file(name, TYPE_SCRIPT)
            if stock_file is None:
                print(f"{name}: no stock script of that name in vz.wad (a new module: nothing to check)")
                continue
            stock = read_script_file(stock_file)
            ours_chunk = out.read_bytes()
            diff = lua_dis.compare(lua_dis.parse_chunk(ours_chunk, 0)[0],
                                   lua_dis.parse_chunk(stock["BINN"], 0)[0], "names")
            mine = read_script_file(script_file(name, ours_chunk))
            meta = [t for t in ("INFO", "DEPS") if mine.get(t) != stock.get(t)]
            if diff or meta:
                failed += 1
                print(f"{name}: DIFFERS" + (f" (INFO/DEPS: {', '.join(meta)})" if meta else ""))
                for line in diff:
                    print(f"  {line}")
            else:
                print(f"{name}: identical to stock (code, constants, local and upvalue names"
                      f"{'; VR regions stripped' if has_vr(text) else ''}), INFO/DEPS identical")
    sys.exit(1 if failed else 0)


def cmd_verify(path, quiet=False, assets_dir=None):
    names = {}
    if assets_dir and (Path(assets_dir) / "package.toml").is_file():
        names = {name_hash(n.encode()): n for n in Assets(assets_dir).model_names()}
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
        print(f'[materials.my_material]   # in models/<my_model>.toml; the key is the engine name: rename; stock material {x.name:08X} of model {model}\n'
              f'blender_material = "my_blender_material"\n'
              f'shader = "{x.shader:08X}"\nsurface = "{x.surface:08X}"\nflags = {flags}\n'
              f'textures = [{tex}]\ncolours = {x.colours}\nscalars = {[hex(s) for s in x.scalars]}\n'
              f'v40 = {x.v40}\nuv = {x.uv}\n# or: copy_stock = "{x.name:08X}", from_model = "{model}"\n'.replace("'", ""))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--assets", default=str(REPO / "assets"), metavar="DIR",
                    help="the asset files' directory (package.toml, {models,scripts}/*.toml)")
    sub = ap.add_subparsers(dest="cmd", required=True)
    b = sub.add_parser("build")
    b.add_argument("-o", "--out", default=str(REPO / "build/data/mc2vr.wad"))
    b.add_argument("--glb-dir", default=str(REPO / "build/assets"))
    b.add_argument("--model-dir", default=str(REPO / "build/assets"))
    b.add_argument("--script-dir", default=str(REPO / "build/assets"))
    b.add_argument("--game-data", help="<GAME_DIR>/data: for the patch_models (skipped without) and "
                                       "materials copied from stock models")
    sub.add_parser("sources")
    sub.add_parser("script-sources")
    cs = sub.add_parser("check-scripts")
    cs.add_argument("--game-data", required=True, help="<GAME_DIR>/data")
    cs.add_argument("--luac", default=str(REPO / "build/win32/bin/mc2vr_luac.exe"))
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
    sh = sub.add_parser("suggest-head")
    sh.add_argument("wad")
    sh.add_argument("models", nargs="+")
    a = ap.parse_args()
    try:
        if a.cmd == "build":
            cmd_build(a)
        elif a.cmd == "sources":
            for s in Assets(a.assets).sources():
                print(s.resolve())
        elif a.cmd == "script-sources":
            for name, src in Assets(a.assets).scripts():
                print(f"{name}|{src.resolve()}")
        elif a.cmd == "check-scripts":
            cmd_check_scripts(a)
        elif a.cmd == "list":
            man = Assets(a.assets)
            for n in man.model_names():
                print(f"{name_hash(n.encode()):08X} {n}")
            for name, p, rig_edits in man.stock_model_patches():
                what = ", ".join((["patch_model"] if p else []) + [r["_file"] for r, _ in rig_edits])
                print(f"{name_hash(name.encode()):08X} {name} ({what})")
            for t in man.template_patches():
                print(f"{WORLD:08X} world ({t['_file']})")
        elif a.cmd == "verify":
            cmd_verify(a.wad, a.quiet, a.assets)
        elif a.cmd == "roundtrip":
            n, same = roundtrip(a.wad, a.regex)
            print(f"{n} models, {same} byte-identical")
            sys.exit(0 if n == same else 1)
        elif a.cmd == "materials":
            cmd_materials(a.wad, a.model)
        elif a.cmd == "suggest-head":
            w = WadReader(a.wad)
            print("\n\n".join(head_report(w.load_model(m), m) for m in a.models))
    except (AssetError, ScriptError, KeyError, OSError) as e:
        sys.exit(f"mc2vr_assets: error: {e}")


if __name__ == "__main__":
    main()
