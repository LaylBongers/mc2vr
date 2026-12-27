# Asset library (C++)

The asset packager ([mod_assets.md](mod_assets.md)): a library, `src/assets/` (`mc2vr_assets`), and a command-line packager over it, `src/packager/` (`mc2vr_packager`). Since 2026-12-26 (ported from a Python packager; history in git). CMake's `mc2vr_wad` runs it ([build.md](build.md#asset-packager)). The packager will also build the client-side patches from the user's game data (stock bytes can't ship), started by the launcher ([Client-side packaging](#client-side-packaging)), and the GTK4 editor is built on the library.

## Layout

- `src/assets/`: the library. A `src/` library like `src/game/`: it is linked into programs (packager, launcher, editor), not an offline script. Headers beside the sources, included as `"assets/<name>.hpp"`, namespace `mc2vr::assets`.
- `src/packager/main.cpp`: the CLI, a thin wrapper; the logic is in the library. In `src/`, not `tools/`: a shipped program (the launcher runs it on the user's machine), not an offline or build-time tool.
- Vendored: `vendor/zlib-1.4/` (deflate core), `vendor/tomlplusplus/` (toml++, header-only TOML), each with a `README.mc2vr` (source, hash) and a small `CMakeLists.txt`.

Modules:

| module | holds |
|---|---|
| `common` | `Bytes`, LE `Reader` / `Writer`, errors, name hashes, the UCFX CRC, half floats and `f32_decimal` ([Floats](#floats-and-determinism)) |
| `value` | `Value`: an asset file's TOML, keys sorted |
| `ucfx` | `Chunk`, `ucfx_read` / `ucfx_write` |
| `model` | the typed `Model` (INFO, HIER, MTRL, SEGM, GEOM / MESH / PRMG typed, unknown chunks raw in place), material flags |
| `wad` | blocks, `sges`, `wad_write`, `WadReader` (64-bit offsets: vz.wad is 2.5 GB; `find_files`: every quality's file of a name; `find_tiers`: the same by quality), `roundtrip` |
| `names` | `NameTable`: the name dictionary ([Names](#names)) |
| `preview` | a Model as triangles to draw, each vertex's skin binding ([Preview](#preview)) |
| `animation` | the skeletal `animation` files (`Animation`: the Havok 5.5 packfile, wavelet / delta / interleaved decoding, `sample(t)`), `pose_nodes`, `stock_animations` ([Animations](#animations)) |
| `animation_table` | the `AnimationTable` files, the best-match lookup, `seat_clip` ([Animations](#animations)) |
| `seat_fit` | `fit-seats`: every car template's driver seat → seated clip → palms → the wheel fit (`src/assets/wheel_fit.hpp`) → `HP_VR_SteeringWheel` placements, each linking the nearest-radius hand-made control template (a `VrSteeringWheel` row; bikes: its handlebars); every first-person seat's seated pelvis → `HP_VR_SeatHips_<seat hardpoint>` and a `VrSeat` row on the seat templates seated there (`seated_clip` / `seated_pelvis` shared with the editor's seated riders); the report and the hand-placement list; the edits filling in the model and template overrides ([vehicle_first_person.md](vehicle_first_person.md#generated-placements)) |
| `weapon_fit` | `fit-weapons`: a full `[VrWeapon]` row on every stock template of Equipment Type 0 (`OneHanded = 1` on EquipmentClass `Pistol`, else the defined defaults, from its `component` definition); the report, the edits filling in the gun template overrides ([weapons.md](weapons.md#two-handed-grip-phase-b-built-2026-12-22-not-live-verified)) |
| `bootstrap` | the bootstrap generators' writes: fill missing keys / rows into an asset file, `--force` overwrites the owned values ([mod_assets.md](mod_assets.md#bootstrap-generators)) |
| `texture` | the `texture` files: `Texture`, `read_texture` / `find_texture`, `texture_rgba` (a software DXT1/3/5 and A8R8G8B8 decoder) ([Textures](#textures)) |
| `json`, `gltf` | a minimal JSON reader, the GLB reader |
| `rigid` | strips, the rigid Model, `check_geometry` |
| `rigs` | HIER hardpoint appends (`append_hardpoints`, `hardpoint_rest`) |
| `heads` | head / seam / body classification |
| `inherit` | `Key`, `Source`, resolved `Table` / `Entry`, `Schema`, `layer` / `merge` / `remove` / `resolve` / `dump` |
| `assets` | `Assets` (discovery, fragments, `included_by`, `check_fragments`), the kinds (`KINDS`, `kind_info`, `inherits`), rigid_model materials, `scale` and `[nodes.*]` hardpoints (`build_rigid`), TOML loading |
| `models` | `ModelSchema` (`stock_model`: the Q3 base file, its ASET slots and a split model's higher-quality files, read once), `build_override` → `ModelOverride{stock, data, split}` (our base file and the byte copies of the stock Q2..Q0 files the package's blocks and the editor's preview use), `stock_models` |
| `components` | the `component` kind: `ComponentDef` (fields in row order, their type, default, enum values; `check` a template's value), `component_def(asset)`, `component_defs(assets)` (name order) ([mod_assets.md](mod_assets.md#vr-components)) |
| `templates` | `World` (with the mod's own component types from their definitions, `World(data, component_defs(assets))`: [mod_assets.md](mod_assets.md#vr-components)), `Comp` (`Comp::mod`: its definition for ours; `Comp::field(hash)`: a schm field; `Field::width` / `bit` / `byte` / `order` decode its offset; `link()`, `field_hash(name)` / `field_name(hash, names)`: the authored names, a link row's `child`), `TemplateSchema`, `template_ref` (a template Name or id as written → the id), `build_world` |
| `scripts` | LuaQ chunk parse (local and upvalue names kept, line info dropped), INFO / DEPS, script files, `strip_vr` |
| `package` | `build_package` (the `build` command as a call), `verify_wad`, `exe_names` |

## Data model (for the editor and the launcher)

- **Formats** are plain structs over the bytes; every on-disk field is a fixed-width type, little-endian; floats are carried as `double` and packed to float32 on write (a value computed in double is rounded once).
- **Authored data:** `Value` (`None/Bool/Int/Float/String/Array/Table`), tables a vector of pairs, keys sorted. toml++ stays private to `assets.cpp`.
- **Resolved data:** `Table` = ordered `Entry`s (`Key` = string or name hash, display `name`, leaf `Value` + `SourceRef`, or a sub-`Table` with its creating source and opaque stock `base` bytes). A key set again keeps its position (a dict's assignment); remove + re-add moves it to the end. `Table::touched`: the table holds something a layer above stock set (itself or a key below it). `Table::rows`: an array of rows (a multi-row component; keys `"0"`, `"1"`, … in array order), replaced whole by `merge`.
- **Editing** (the editor, [editor.md](editor.md)): `Layer` edits one asset file by key path (`set`, `erase`, `replace`: the undo hook) and saves it in the canonical form (`toml_writer`; `mc2vr_packager format [--check]` for a whole dir); unsaved layers reach resolving through `Assets::set_data`. `Layer::dirty` = the data isn't `identical` (sorted) to the baseline, the file's data as loaded / saved / reverted, so an edit back to the original isn't dirty ([editor.md](editor.md#dirty-state)). `preview` turns a built Model into triangles and a rest skeleton for display ([Preview](#preview)).
- **New files:** `Assets::add(file, data)` adds an asset file not on disk (`<category>/[<folder>/…]<name>.toml`), checked as discovery checks a file (one shared check, `Assets::insert`: category, kind, fields, a free engine name / fragment path; refused if the file exists); a `Layer` over it has no baseline (`on_disk` false, dirty, `revert` refuses) until `save` writes it, creating the directory. `Assets::remove(file)` forgets one (a new layer dropped unsaved). `category_kinds(cat)` = the kinds a category directory holds. The editor's `Project::create` builds on them ([editor.md](editor.md#new-files)).
- <a id="names"></a>**Names:** `NameTable` = engine names by name hash, merged from sources in order (the first name of a hash wins): `read(file)` (a `.csv` with a `name` column, else one name per line, `#` comments, a leading `!` = confirmed, read alike), `add(name)` (8 hex digits ignored: no name, [mod_assets.md](mod_assets.md#identifiers)) / `add(hash, name)` / `add_all(map)`; `label(hash)` = `name (HASH)` or `HASH`, `label(text)` the same for an 8-hex value. The editor builds one ([editor.md](editor.md#names)); the table files: [asset_names.md](reverse_engineering/asset_names.md#name-table).
- **Stock listing:** `stock_models(WadReader)` = a wad's Models (ASET class 19) as `{hash, name}`, the name from the world instance files (ASET class 9, type `E6B81A54`: `_<model> 0x<id>` strings; 1,085 of vz.wad's 3,007; each block read once, nothing decoded) or empty. Templates are listed from `World::names`. The editor's stock root uses both ([editor.md](editor.md#stock-root)).
- **Kinds:** `KINDS` lists every asset kind with its inheritance rules (`KindInfo`: `inherits` = `inherits` / `include` / `remove` apply, `removes` = `remove` is built for it, `fragment_of` = the kind a fragment merges into; `kind_info(kind)`, `inherits(kind)`, `fragment_target(kind)`): discovery's checks and the editor read them. The inheriting kinds plug in a `Schema` (`canon`, `stock`, `removable`, `rows`, `describe`, `from_scratch`: whether an asset may have no `inherits`, a template only): `ModelSchema` / `TemplateSchema`. Provenance is `Source{label, stock}` per leaf and table: the editor's inherited / overridden view.
- **Package build:** `build_package(Assets, BuildOptions{glb_dir, script_dir, game_data})` → `BuildOutput{wad, files, counts, messages}`; nothing is written by the library. Errors are exceptions (`Error` and subclasses: `AssetError`, `InheritError`, `ModelError`, `TemplateError`, `ScriptError`, `FormatError`, `ValueError`), the message carrying file and key path. Messages and dumps show values as inline TOML (`value_text`; `(none)` for a missing one), keys as TOML keys, unnamed hashes as 8 hex digits.

## Preview

`preview(model, lod_mask, split)` (the editor's viewport, [editor.md](editor.md#viewport)): the triangles of the LOD sets in `lod_mask` in model space, the rest skeleton, the bounding box.
- Per vertex: position, normal (the stream's, else smooth ones computed), UV (TEXCOORD0 of stream 0: FLOAT16_2 / FLOAT2 …, D3D's v down; 0 where the layout has none).
- `ranges`: one per PRMT draw range of a mesh slot drawn at a node, covering `indices` in order: the material (an index into `materials`, the base file's MTRL: name, first texture = the diffuse, flag word; −1 for an index out of range), the GEOM slot and the SEGM node (−1: a slot no SEGM entry names). What a material or triangle selection would need.
- **Skin binding** (what a pose moves, [Animations](#animations)): per vertex 4 `joints` (indices into `binds`) and 4 `weights` (summing to 1). A bind = a node and the matrix taking a model-space rest vertex into its space: a SKIN PRMG's palette bone (INFO 0x38's `{first node, count}` runs expanded, BLENDINDICES UBYTE4 into it, BLENDWEIGHT UBYTE4N / 255) binds by the node's HIER inverse bind (the engine's palette: inverse bind × node matrix); a rigid mesh's vertices bind to their node by the inverse of its rest (they ride it); anything else to no node (stays). Inverse binds aren't the inverse rest everywhere (in `pmc_hum_mattias` 10 nodes differ, `Bone_Root` by its full 1.065 m height), so each kind keeps its own. `preview_nodes(model)` = the nodes alone (hash, parent, model-space rest, HIER local, inverse bind).
- A split model's GEOM-only Q2..Q0 files (`split`: the stock files, or an override's copies, `ModelOverride::split`) fill the rest of the slot table; their ranges index the base file's materials. Slots whose layout isn't decoded are skipped and counted (`skipped_slots`).

## Animations

Format: [animation_format.md](reverse_engineering/animation_format.md), binding: [animation_binding.md](reverse_engineering/animation_binding.md), tables: [vehicle_seat_animations.md](reverse_engineering/vehicle_seat_animations.md).
- `Animation::read(file)`: the UCFX chunks by position (info, data, trnm, evnt; a `MANM` material animation is a `FormatError`), the packfile's `__data__` section with its local / global fixups (pointers) and virtual fixups (classes), the container's one animation. `kind()` (wavelet / delta / interleaved), `duration()`, `frames()`, `fps()` = (frames − 1) / duration, `tracks()`, `bones()` (trnm: track i's bone hash), `root_track()`.
- `sample(t)` = every track's local `QsTransform` as the engine samples: time → frame and fraction (clamped at the last pair), the dynamic DOFs of both frames decoded (wavelet block: sparse stream, dequantise, the 8-point inverse; delta block: dense stream and running sum), lerped, then recomposed through the u16 track masks with the static DOFs (the ±2 w marker), quaternions normalised. Interleaved clips lerp the stored transforms (the shorter way). `frame(f)` one frame. Only blockSize 8 is decoded (every stock wavelet clip).
- `pose_nodes(nodes, clip, tracks)`: each track sets the local translation + rotation of the first node of its bone hash; other nodes keep their HIER local; model space rebuilt parents first, scale dropped (as the engine's node matrices); `Bone_Root`'s translation lock not applied. Returns the nodes with `local` and `rest` posed (what a View draws and a pose's skinning reads).
- `AnimationTable::read`, `find_best(key)` (only the key's columns compared: exact +2, row 0's wildcard +1, the first highest from row 1; −1 if none), `cell(row, column)`; `find_animation_table(wad, hash)`. `seat_clip(actions, vehicles, class, name, seat, action)`: action table {Stance InVehicle, Seat, Action} → AnimationHandles, vehicle table {Handle, VehicleClass, VehicleName, SeatName} → Animation, else the default rider clip (`fallback`); `own` = the action row names this seat and action (not a wildcard row).
- Checked against the research scripts (2026-12-27): all 4,232 skeletal clips of vz.wad decode; frames of a wavelet, a delta and an interleaved clip match the prototype to 1e-5; the W8 driver's idle palms on `pmc_hum_mattias` land on the note's values; W8's seat_clip gives idle `443366EE` and the four steer clips of the note.
- `stock_animations(wad)` = the Animations (ASET class 16) with the block holding each (the editor's folders).

## Textures

`find_texture(wad, hash)` = `read_texture(wad.find_tiers(hash, TYPE_TEXTURE))`: the INFO (size, levels, format, sampler flags, tier masks), the levels assembled from the tiers' BODYs (Q3's small ones, Q2..Q0's large ones), level 0 first; a cube's face 0 only; the contiguous run of levels ending at the smallest when a tier is missing (`first_level`). A BODY that doesn't match its levels is a `FormatError`. Format: [reverse_engineering/texture_format.md](reverse_engineering/texture_format.md). `texture_rgba` decodes one level to RGBA8 (the editor's fallback where the driver has no S3TC).

## Build

```
cmake -S src/assets -B build/host            # native, standalone: library, packager (+ the editor)
cmake --build build/host
build/host/bin/mc2vr_packager --assets assets build --game-data <GAME_DIR>/data -o … --model-dir …
```

```
cmake -S src/assets -B build/host-win64 -DCMAKE_TOOLCHAIN_FILE=cmake/x86_64-w64-mingw32.cmake   # Windows
```

- Its own CMake project when configured standalone (`src/assets/CMakeLists.txt`, which adds `src/packager` and the optional editor); from a parent project, `add_subdirectory(src/assets)` gives the `mc2vr_assets` target (the parent adds `src/packager` itself). The top-level win32 configure uses that interface natively (`cmake/host_packager`) for the wad ([build.md](build.md#asset-packager)).
- **Targets (the user's call, 2026-12-26): native Linux and win64 only**, for the editor and the packager alike; win32 is not a deploy architecture (only the carrier is, because the game is). A 32-bit configure is refused (`FATAL_ERROR`). Nothing links the library as win32: the win32 launcher will run the win64 packager as a process ([Client-side packaging](#client-side-packaging)). Still no word-size assumptions (fixed-width on-disk fields, `uint64_t` file offsets).
- C++20 (`cxx_std_20`, PUBLIC). `-ffp-contract=off`: deterministic outputs need plain IEEE double arithmetic ([Floats](#floats-and-determinism); no FMA contraction; x86-64 computes doubles in SSE2, no x87 excess precision, which is what an i386 build would have needed `-msse2 -mfpmath=sse` for).
- **zlib 1.4 vendored** (not the system's): the wad's deflate bytes must not depend on the platform. Another zlib version may deflate differently (the wad would still load, but its bytes would change).

## TOML

Decision (2026-12-26, re-evaluated twice): **toml++ v3.4.0** (`vendor/tomlplusplus/`), replacing toml11 v4.4.0.

- toml11 was chosen for document order (order was data: keyed rows; then a model's new nodes were appended in document order) and comment / format preservation (an editor writing files back). None of it holds now: ordered rows are arrays, new nodes get a canonical order ([mod_assets.md](mod_assets.md#model)), and asset files carry no comments (the editor writes them in a canonical form). Where the engine doesn't care about order, the files don't either; keeping document order only for parity with the former Python packager was rejected.
- **Key order carries no meaning**: toml++'s tables are sorted maps (by key bytes), so the loader sees identical `Value`s whatever the file's order. Nothing depends on key order: templates write components in the stock `world`'s order and fields by offset, rows / `include` / `remove` are arrays, materials apply by hash, new nodes are ordered canonically, discovery is by file name.
- toml++ for the editor: sorted tables = canonical output, and a serializer (`toml::toml_formatter`) with `<charconv>` number printing.
- **Locale:** built with `TOML_FLOAT_CHARCONV=1` (vendor `CMakeLists.txt`; toml++ defaults GCC to an iostream fallback): floats are parsed with `std::from_chars` and printed with `std::to_chars`, locale-independent by definition and correctly rounded / shortest round-trip, on glibc and MinGW alike (GCC 16 libstdc++ on both). The library's own float parser for toml11 is gone.
- Both MIT, header-only, maintained; compile cost is one TU either way (only `assets.cpp` includes it). TOML syntax errors read `<file>: <description> (at line L, column C)`.

## Client-side packaging

Plan (implementation later): the user's game data can't ship, so the parts of `mc2vr.wad` built from stock bytes (overridden models, the patched `world`) are built on the user's machine. The **win32 launcher starts the win64 `mc2vr_packager.exe` as a separate process**, the way it starts the win64 poser server ([launcher.md](launcher.md#launch-sequence), step 4): `build --game-data <GAME_DIR>\data` with the shipped asset files and exported inputs, before injecting the carrier; a failure stops the launch with the packager's message. The packager ships next to the launcher (deploy dir `<GAME_DIR>/mc2vr/`). On Linux the editor runs the native build directly.

## Floats and determinism

The wad's bytes must not depend on the compiler or the platform, so the float rules are fixed; nothing reproduces the retired Python packager's arithmetic any more (dropped 2026-12-26: our models' bytes came out unchanged anyway).

- Plain IEEE double arithmetic, sums in a fixed order (`rigs`, `gltf`, `rigid`), no FMA contraction (`-ffp-contract=off`), SSE2 doubles (64-bit only). Degrees to radians: `x * (pi / 180)`.
- **Half floats** (vertex streams, AREA; `half_from_double` in `common`): IEEE binary16 rounded once from the double, to nearest, ties to even, not through float32 (that would round twice); `-0.0` keeps its sign; a value that isn't finite or rounds past 65504 is an error. The engine decodes them as IEEE halves; round-to-nearest-even is the standard conversion.
- **float32** fields: one conversion from the double, to nearest. Stock float32 values shown in asset files and dumps (`f32_decimal`): the shortest decimal that reads back as the same float32 (`std::to_chars(float)`). Text is written with `toml_float` (shortest round-trip), also in messages and dumps.
- Display-only rounding: a stock node's `offset` in a resolved model to 0.1 mm (`std::round(x * 1e4) / 1e4`).
- deflate: the vendored zlib, level 9, raw window 15, memLevel 8, one `Z_NO_FLUSH`-then-`Z_FINISH` call sequence.
- `sin` / `cos` come from the platform's libm (glibc natively, mingw-w64 on Windows): identical on the tested rotations; a different libm could differ in the last bit (only for non-zero hardpoint rotations).
- Engine names hash their bytes (`name_hash`, the engine's case folding); script DEPS and the module match go by that hash too.

## OPEN

- Editor needs not built yet: source positions of keys for error highlighting. (Built: the canonical writer `toml_writer`, layer editing `layer`, the model `preview`, `animation`; [editor.md](editor.md).)
- Animations: the wavelet lifting passes for blocks > 8 and float tracks (no stock clip has them); `evnt` isn't read; who renormalises the engine's lerped quaternions is still OPEN ([animation_format.md](reverse_engineering/animation_format.md#open)).
- **Client-side packaging** in the launcher ([plan](#client-side-packaging)).
- Quirk: an empty block's `sges` stream (a 0-byte segment) reads back as 64 KB; blocks always hold their count, so it never happens.
