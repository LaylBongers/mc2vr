#!/usr/bin/env bash
# The C++ asset packager (src/packager, built as build/host/bin/mc2vr_packager) against the Python reference
# (tools/mc2vr_assets), byte for byte (docs/asset_library.md "Validation"). Needs the game data
# (GAME_DIR from launch.conf) and the exported inputs in build/assets (*.glb, *.luac: the win32
# mc2vr_wad target makes them). Snapshots assets/ and the inputs first, so a concurrent edit
# can't skew the comparison; everything goes to a temp dir, nothing into build/.
#   cmake -S src/assets -B build/host && cmake --build build/host && tools/test/assets_compare.sh [--roundtrip]
set -euo pipefail
REPO="$(cd "$(dirname "$0")/../.." && pwd)"
PKG="$REPO/build/host/bin/mc2vr_packager"
source <(grep -E '^GAME_DIR=' "$REPO/launch.conf")
GD="$GAME_DIR/data"
T="$(mktemp -d /tmp/mc2vr_assets_compare.XXXXXX)"
trap 'rm -rf "$T"' EXIT
mkdir -p "$T/in"
cp -r "$REPO/assets" "$T/assets"
cp "$REPO"/build/assets/*.glb "$REPO"/build/assets/*.luac "$T/in/"
py() { (cd "$REPO" && python3 -I tools/mc2vr_assets --assets "$T/assets" "$@"); }
cpp() { "$PKG" --assets "$T/assets" "$@"; }
fail=0
same() {   # label, file a, file b
    if cmp -s "$2" "$3"; then echo "same      $1"; else echo "DIFFERENT $1"; fail=1; fi
}

for gd in "" "$GD"; do
    tag=${gd:+gd}; tag=${tag:-nogd}
    args=(--glb-dir "$T/in" --script-dir "$T/in")
    [ -n "$gd" ] && args+=(--game-data "$gd")
    py build "${args[@]}" -o "$T/py_$tag.wad" --model-dir "$T/py_$tag" > /dev/null
    cpp build "${args[@]}" -o "$T/cpp_$tag.wad" --model-dir "$T/cpp_$tag" > /dev/null
    same "build ($tag): wad" "$T/py_$tag.wad" "$T/cpp_$tag.wad"
    for f in "$T/py_$tag"/*; do
        same "build ($tag): $(basename "$f")" "$f" "$T/cpp_$tag/$(basename "$f")"
    done
    [ "$(ls "$T/py_$tag" | wc -l)" = "$(ls "$T/cpp_$tag" | wc -l)" ] || { echo "DIFFERENT per-model file sets"; fail=1; }
done

# Key order carries no meaning: every asset file rewritten with its keys reversed at every level
# (tables as [headers], rows as [[arrays]]) must give the same wad from both packagers.
python3 -I - "$T/assets" "$T/shuffled" <<'PY'
import json, pathlib, sys, tomllib
src, dst = pathlib.Path(sys.argv[1]), pathlib.Path(sys.argv[2])
def key(k):
    return k if k and all(c.isalnum() or c in "_-" for c in k) else json.dumps(k)
def val(v):
    if isinstance(v, bool): return "true" if v else "false"
    if isinstance(v, (int, float)): return repr(v)
    if isinstance(v, str): return json.dumps(v)
    if isinstance(v, list): return "[" + ", ".join(val(x) for x in v) + "]"
    return "{" + ", ".join(f"{key(k)} = {val(x)}" for k, x in reversed(v.items())) + "}"
def rows(v): return isinstance(v, list) and v and all(isinstance(x, dict) for x in v)
def emit(d, h, out):
    items = list(reversed(d.items()))
    out += [f"{key(k)} = {val(v)}" for k, v in items if not isinstance(v, dict) and not rows(v)]
    for k, v in items:
        if isinstance(v, dict):
            out.append(f"[{'.'.join(h + [key(k)])}]"); emit(v, h + [key(k)], out)
        elif rows(v):
            for r in v:
                out.append(f"[[{'.'.join(h + [key(k)])}]]"); emit(r, h + [key(k)], out)
for f in src.rglob("*"):
    g = dst / f.relative_to(src)
    if f.is_dir(): continue
    g.parent.mkdir(parents=True, exist_ok=True)
    if f.suffix == ".toml":
        out = []; emit(tomllib.loads(f.read_text()), [], out); g.write_text("\n".join(out) + "\n")
        assert tomllib.loads(g.read_text()) == tomllib.loads(f.read_text()), f
    else:
        g.write_bytes(f.read_bytes())
PY
args=(--glb-dir "$T/in" --script-dir "$T/in" --game-data "$GD")
(cd "$REPO" && python3 -I tools/mc2vr_assets --assets "$T/shuffled" build "${args[@]}" -o "$T/py_shuf.wad" --model-dir "$T/py_shuf") > /dev/null
"$PKG" --assets "$T/shuffled" build "${args[@]}" -o "$T/cpp_shuf.wad" --model-dir "$T/cpp_shuf" > /dev/null
same "build (keys reversed, gd): py wad" "$T/py_gd.wad" "$T/py_shuf.wad"
same "build (keys reversed, gd): cpp wad" "$T/py_gd.wad" "$T/cpp_shuf.wad"

for c in list sources script-sources; do
    py $c > "$T/py.txt"; cpp $c > "$T/cpp.txt"; same "$c" "$T/py.txt" "$T/cpp.txt"
done
py verify "$T/py_gd.wad" > "$T/py.txt"; cpp verify "$T/py_gd.wad" > "$T/cpp.txt"; same "verify (ours)" "$T/py.txt" "$T/cpp.txt"
for w in shell.wad Loading.wad; do
    py verify "$GD/$w" > "$T/py.txt"; cpp verify "$GD/$w" > "$T/cpp.txt"; same "verify $w" "$T/py.txt" "$T/cpp.txt"
done
for f in "$T"/assets/{models,templates,rigs}/*.toml; do
    rel="${f#"$T/assets/"}"; rel="${rel%.toml}"
    grep -qE '^kind = "(model|template|model_fragment|template_fragment)"' "$f" || continue
    py resolve "$rel" --game-data "$GD" > "$T/py.txt" 2>&1 || true
    cpp resolve "$rel" --game-data "$GD" > "$T/cpp.txt" 2>&1 || true
    same "resolve $rel" "$T/py.txt" "$T/cpp.txt"
done
py suggest-head "$GD/vz.wad" pmc_hum_jen pmc_hum_mattias > "$T/py.txt"
cpp suggest-head "$GD/vz.wad" pmc_hum_jen pmc_hum_mattias > "$T/cpp.txt"
same "suggest-head" "$T/py.txt" "$T/cpp.txt"
py materials "$GD/vz.wad" 9C318A56 > "$T/py.txt"; cpp materials "$GD/vz.wad" 9C318A56 > "$T/cpp.txt"
same "materials" "$T/py.txt" "$T/cpp.txt"

if [ "${1:-}" = "--roundtrip" ]; then
    echo "roundtrip vz.wad P000_Q3|P001_Q2 (C++; expect 4243 models, 4242 byte-identical):"
    cpp roundtrip "$GD/vz.wad" 'P000_Q3|P001_Q2' | tail -1 || true
fi
[ $fail = 0 ] && echo "OK: the C++ packager matches the Python reference" || echo "FAILED"
exit $fail
