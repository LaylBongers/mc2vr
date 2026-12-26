# Asset library (C++)

The C++ port of the asset packager `tools/mc2vr_assets/` ([mod_assets.md](mod_assets.md)): a library, `src/assets/` (`mc2vr_assets`), and a command-line packager over it, `src/packager/` (`mc2vr_packager`). Since 2026-12-26. First step of the asset toolset: the packager will build the client-side patches from the user's game data (stock bytes can't ship), started by the launcher ([Client-side packaging](#client-side-packaging)), and the GTK4 editor will be built on the library. **The Python tool stays the reference** and CMake's `mc2vr_wad` still runs it; switching over is a separate step (OPEN).

## Layout

- `src/assets/`: the library. A `src/` library like `src/game/`: it is linked into programs (packager, launcher, editor), not an offline script. Headers beside the sources, included as `"assets/<name>.hpp"`, namespace `mc2vr::assets`.
- `src/packager/main.cpp`: the CLI, a thin wrapper; the logic is in the library. In `src/`, not `tools/`: a shipped program (the launcher runs it on the user's machine), not an offline or build-time tool.
- `tools/test/test_assets.cpp`: unit tests (no game data). `tools/test/assets_compare.sh`: the byte-exact comparison with the Python reference (needs game data).
- Vendored: `vendor/zlib-1.4/` (deflate core), `vendor/tomlplusplus/` (toml++, header-only TOML), each with a `README.mc2vr` (source, hash) and a small `CMakeLists.txt`.

The modules mirror the Python's, one to one:

| C++ | Python | holds |
|---|---|---|
| `common` | `tdb_dump.name_hash`, `formats.hash_of` | `Bytes`, LE `Reader` / `Writer`, errors, name hashes, the UCFX CRC |
| `pynum` | (CPython semantics) | half floats (`struct "e"`), `math.dist`, `round`, `round_f32`, `repr(float)`, `Num` + `sum()` |
| `value` | tomllib's dicts | `Value`: an asset file's TOML, tables in document order |
| `ucfx` | `formats` | `Chunk`, `ucfx_read` / `ucfx_write` |
| `model` | `formats` | the typed `Model` (INFO, HIER, MTRL, SEGM, GEOM / MESH / PRMG typed, unknown chunks raw in place), material flags |
| `wad` | `formats` | blocks, `sges`, `wad_write`, `WadReader` (64-bit offsets: vz.wad is 2.5 GB), `roundtrip` |
| `json`, `gltf` | `gltf` | a minimal JSON reader, the GLB reader |
| `rigid` | `rigid` | strips, the rigid Model, `check_geometry` |
| `rigs` | `rigs` | HIER record appends |
| `heads` | `heads` | head / seam / body classification |
| `inherit` | `inherit` | `Key`, `Source`, resolved `Table` / `Entry`, `Schema`, `layer` / `merge` / `remove` / `resolve` / `dump` |
| `assets` | `assets` | `Assets` (discovery, fragments, `included_by`, `check_fragments`), rigid_model materials and variants, TOML loading |
| `models` | `models` | `ModelSchema`, `build_override` |
| `templates` | `templates` | `World`, `Comp`, `TemplateSchema`, `build_world` |
| `scripts` | `scripts`, `lua_dis` (parse) | LuaQ chunk parse, INFO / DEPS, script files, `strip_vr` |
| `package` | `__main__` | `build_package` (the `build` command as a call), `verify_wad`, `exe_names` |

## Data model (for the editor and the launcher)

- **Formats** are plain structs over the bytes; every on-disk field is a fixed-width type, little-endian; floats are carried as `double` and packed to float32 on write (as the reference: a value computed in double is rounded once).
- **Authored data:** `Value` (`None/Bool/Int/Float/String/Array/Table`), tables a vector of pairs, keys sorted. toml++ stays private to `assets.cpp`.
- **Resolved data:** `Table` = ordered `Entry`s (`Key` = string or name hash, display `name`, leaf `Value` + `SourceRef`, or a sub-`Table` with its creating source and opaque stock `base` bytes). A key set again keeps its position (a dict's assignment); remove + re-add moves it to the end. `Table::rows`: an array of rows (a multi-row component; keys `"0"`, `"1"`, … in array order), replaced whole by `merge`.
- **Kinds** plug in a `Schema` (`canon`, `stock`, `removable`, `rows`, `describe`); `ModelSchema` / `TemplateSchema` are the two inheriting kinds. Provenance is `Source{label, stock}` per leaf and table: the editor's inherited / overridden view.
- **Package build:** `build_package(Assets, BuildOptions{glb_dir, script_dir, game_data})` → `BuildOutput{wad, files, counts, messages}`; nothing is written by the library. Errors are exceptions (`Error` and subclasses: `AssetError`, `InheritError`, `ModelError`, `TemplateError`, `ScriptError`, `FormatError`, `ValueError`), the message carrying file and key path as the reference's.

## Build

```
cmake -S src/assets -B build/host            # native, standalone: library, packager, tests
cmake --build build/host
build/host/bin/mc2vr_assets_test             # or: ctest --test-dir build/host
build/host/bin/mc2vr_packager --assets assets build --game-data <GAME_DIR>/data -o … --model-dir …
```

```
cmake -S src/assets -B build/host-win64 -DCMAKE_TOOLCHAIN_FILE=cmake/x86_64-w64-mingw32.cmake   # Windows
```

- Its own CMake project when configured standalone (`src/assets/CMakeLists.txt`, which adds `src/packager` and the test); from a parent project, `add_subdirectory(src/assets)` gives the `mc2vr_assets` target (the parent adds `src/packager` itself). Not wired into the top-level `CMakeLists.txt` yet.
- **Targets (the user's call, 2026-12-26): native Linux and win64 only**, for the editor and the packager alike; win32 is not a deploy architecture (only the carrier is, because the game is). A 32-bit configure is refused (`FATAL_ERROR`). Nothing links the library as win32: the win32 launcher will run the win64 packager as a process ([Client-side packaging](#client-side-packaging)). Still no word-size assumptions (fixed-width on-disk fields, `uint64_t` file offsets).
- C++20 (`cxx_std_20`, PUBLIC). `-ffp-contract=off`: the byte-exact outputs need plain IEEE double arithmetic (no FMA contraction; x86-64 computes doubles in SSE2, no x87 excess precision, which is what an i386 build would have needed `-msse2 -mfpmath=sse` for).
- **zlib 1.4 vendored** (not the system's): the wad's deflate bytes must not depend on the platform. 1.4 = the Python reference's runtime zlib here; another zlib version may deflate differently (the wad would still load, but the byte comparison would fail).

## TOML

Decision (2026-12-26, re-evaluated twice): **toml++ v3.4.0** (`vendor/tomlplusplus/`), replacing toml11 v4.4.0.

- toml11 was chosen for document order (order was data: keyed rows; then a model's new nodes were appended in document order) and comment / format preservation (an editor writing files back). None of it holds now: ordered rows are arrays, new nodes get a canonical order ([mod_assets.md](mod_assets.md#model)), and asset files carry no comments (the editor writes them in a canonical form). Where the engine doesn't care about order, the files don't either; keeping document order only for parity with the Python reference was rejected.
- **Key order carries no meaning**: toml++'s tables are sorted maps (by key bytes), and the reference's `assets.load` sorts every table the same way, so both see identical `Value`s whatever the file's order (checked by `assets_compare.sh`: a key-reversed copy of `assets/` builds the same wad from both). Nothing depends on key order: templates write components in the stock `world`'s order and fields by offset, rows / `include` / `remove` are arrays, materials apply by hash, new nodes are ordered canonically, discovery is by file name.
- toml++ for the editor: sorted tables = canonical output, and a serializer (`toml::toml_formatter`) with `<charconv>` number printing.
- **Locale:** built with `TOML_FLOAT_CHARCONV=1` (vendor `CMakeLists.txt`; toml++ defaults GCC to an iostream fallback): floats are parsed with `std::from_chars` and printed with `std::to_chars`, locale-independent by definition and correctly rounded / shortest round-trip, on glibc and MinGW alike (GCC 16 libstdc++ on both). The library's own float parser for toml11 is gone.
- Both MIT, header-only, maintained; compile cost is one TU either way (only `assets.cpp` includes it). TOML syntax error messages differ from tomllib's (`<file>: <description> (at line L, column C)`); only those.

## Client-side packaging

Plan (implementation later): the user's game data can't ship, so the parts of `mc2vr.wad` built from stock bytes (overridden models, the patched `world`) are built on the user's machine. The **win32 launcher starts the win64 `mc2vr_packager.exe` as a separate process**, the way it starts the win64 poser server ([launcher.md](launcher.md#launch-sequence), step 4): `build --game-data <GAME_DIR>\data` with the shipped asset files and exported inputs, before injecting the carrier; a failure stops the launch with the packager's message. The packager ships next to the launcher (deploy dir `<GAME_DIR>/mc2vr/`). On Linux the editor runs the native build directly.

## Byte-exactness: what it takes

The Python's floats decide bytes (half-float vertices, HIER matrices, AREA, bounding spheres), so the library reproduces CPython's arithmetic, not just the formulas:

- `sum()` is Neumaier-compensated for floats since Python 3.12, with an exact int prefix; the reference's matrices mix literal ints (`0`, `1`) with floats. `py::Num` carries int-or-float and `py::sum` follows `builtin_sum_impl`; `rigs` and `gltf` compute in it. A naive `+=` loop differs in the last bit and in the sign of zero.
- `struct.pack("<e")` rounds the double directly to half (`PyFloat_Pack2`), not through float32; `-0.0` stays `0x8000`.
- `math.dist` is CPython's `vector_norm` (fma-based correction); `round(x, 4)` and `"%.{n}g"` are correctly rounded (`std::to_chars`); `math.radians` is `x * (pi / 180)`.
- deflate: `compressobj(9, DEFLATED, -15)`, memLevel 8, the same `Z_NO_FLUSH`-then-`Z_FINISH` call sequence.
- `sin` / `cos` come from the platform's libm (glibc natively, mingw-w64 on Windows): identical on the tested rotations; a different libm could differ in the last bit (only for non-zero record rotations).

## Validation

2026-12-26, the port:

- `tools/test/assets_compare.sh --roundtrip` (snapshot of `assets/` with C4 / Detonator templates and the belt records): **the wad and every per-model file byte-identical** to the Python's, without `--game-data` (15 rigid models, 3 scripts) and with it (+ 16 overridden player models, `world.tdb`); identical text from `list`, `sources`, `script-sources`, `verify` (ours, shell.wad, Loading.wad), `resolve` of all 20 inheriting assets and fragments, `suggest-head`, `materials`.
- `roundtrip vz.wad 'P000_Q3|P001_Q2'`: 4,243 Models, **4,242 byte-identical** (the known `402B00E9` without a CSUM trailer), as the Python (5 s).
- A stress asset set (fragments over fragments' keys, `remove` of a row and a component, a derived template inheriting our override, material `colours` / `uv` / `textures` / `shader` / `scalars`, chained records with non-zero rotations, a scaled rigid model): byte-identical, `resolve` identical; 24 error cases (bad components, fields, values, row keys, remove paths, includes, kinds, flags, the head-hiding check, stock nodes, ids): identical messages, except TOML syntax errors (the parsers word them differently).
- Cross builds (`/tmp` build dirs, run under Wine): win64 and i686 packagers produce the same bytes (base and stress sets); the unit tests pass on all three. (i686 dropped since, [Build](#build).)
- `mc2vr_assets_test`: 117 checks (hashes, CPython number semantics, UCFX / sges / wad round trips, flags, strips and a built model, LuaQ INFO / DEPS, TOML order, the resolver's order / provenance / remove, a whole package from a generated GLB, a synthetic template database: overrides, fragments, row removal, new keyed rows, flags, a derived template, errors).

2026-12-26, row arrays (multi-row components as `[[…]]` arrays, `remove` of whole components only), comments moved out of the asset files, the CLI moved to `src/packager`, i686 dropped:

- The wad and every per-model file **byte-identical to the outputs before the change**, without and with `--game-data`: the Python, the native C++ and the win64 C++ (under Wine) packagers; `tools/test/assets_compare.sh --roundtrip`: all outputs and texts identical between C++ and Python, roundtrip 4,242 / 4,243 as before.
- The old stress case `remove = ["Label.1"]` + `[Pickup.0] Radius = 2.0` (+ a removed component, a new EquipmentDock row) against its restated-array form (the two kept Label rows, both Pickup rows pasted from `resolve`, Radius edited): `world` byte-identical (the old implementation from git vs the new one; Python, native and win64 C++).
- 13 error cases (keyed rows, single-row removal, field removal, a non-table array, a bad row field, `[[…]]` for a single-row component, too deep, a fragment's bad row, with and without game data): identical messages from both implementations.
- `mc2vr_assets_test`: 121 checks, native and win64 (a row array replacing stock rows, a restated row's bytes, an empty array, keyed rows and single-row removal refused, a row field's error).

2026-12-26, canonical node order and toml++:

- The 16 player models change once, only in HIER (every other chunk and `world.tdb` identical): the same records (hash, parent, local, inverse bind, bbox, flag), the stock nodes unmoved; the three belt records reordered (`HP_BeltSecondary`, then `_C4`, `_Detonator`, `_Grenade`). Without game data the wad is unchanged.
- Python, native C++ and win64 C++ byte-identical to each other, with and without `--game-data`; `assets_compare.sh --roundtrip` all same, including the key-reversed asset copy; roundtrip 4,242 / 4,243; the row-array stress set and the error cases unchanged; `mc2vr_assets_test` 122 checks, native and win64.

## OPEN

- **Switch-over:** CMake's `mc2vr_wad` to the C++ packager (a native host build next to the win32 configure), then retire the Python. Not before a few asset changes have gone through both.
- **Not ported:** `check-scripts` (Wine + `lua_dis.py compare`; the CLI points at the Python). `lua_dis`'s disassembly / compare.
- **Editor needs not built yet:** writing asset files in the canonical form (a writer over `Value`: [TOML](#toml)), source positions of keys for error highlighting.
- **Client-side packaging** in the launcher ([plan](#client-side-packaging)).
- Quirk kept from the reference: an empty block's `sges` stream (a 0-byte segment) reads back as 64 KB; blocks always hold their count, so it never happens.
