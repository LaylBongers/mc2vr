# Mod assets: `mc2vr.wad`

The mod's own wad: new models in the engine's own formats, laid out as the original pipeline exports them, built from source assets in `assets/` (no game data needed), plus opt-in overrides of stock models and templates ([Inheritance](#inheritance)), our versions of stock scripts ([mod_scripts.md](mod_scripts.md)). Pipeline since 2026-12-24. Formats: [reverse_engineering/asset_pipeline.md](reverse_engineering/asset_pipeline.md), [reverse_engineering/wad_format.md](reverse_engineering/wad_format.md). First user: the visible steering wheel ([vehicle_first_person.md](vehicle_first_person.md#wheel)).

## Pipeline

- **Sources** (`assets/`, committed): one TOML file per asset, `assets/<category>/<name>.toml` (what a .blend can't hold), next to its sources (`*.blend` authored in Blender, `*.lua`), and `assets/package.toml` ([Asset files](#asset-files)).
- **Step A, export:** `blender -b --factory-startup <x.blend> --python tools/blender_export_gltf.py -- build/assets/<x>.glb`: Blender's built-in glTF exporter, standard +Y-up glTF; options this Blender doesn't know are skipped.
- **Step B, convert + pack:** `python3 -I tools/mc2vr_assets build [--game-data <GAME_DIR>/data]`: asset files + `.glb` → `build/assets/<model>.model` (one UCFX Model each) + `build/data/mc2vr.wad`. Pure Python (`tomllib`, own GLB reader), deterministic. Overridden stock models (`model`) and the patched `world` (`template`) only with `--game-data`, else left out with a message.
- **CMake** (top-level `CMakeLists.txt`, win32 configure; target `mc2vr_wad`, in `ALL`): one custom command per .blend (DEPENDS the .blend and the export script), one for the wad (DEPENDS the asset files, the .glbs, `tools/mc2vr_assets/*.py`, `tools/tdb_dump.py`). The asset files are globbed (`assets/*.toml`, `assets/{models,rigs,templates,scripts}/*.toml`, `CONFIGURE_DEPENDS`: adding or removing one re-configures) and each is a configure dependency (they name the sources: `mc2vr_assets sources` / `script-sources`); the configure writes the list to `<build>/mc2vr_asset_files.txt` only when it changes, and the wad DEPENDS on it, so a removed asset repacks. Blender is required at configure (`find_program`; `-DBLENDER_EXECUTABLE=` to point at one). **Game data is opt-in:** cache variable `MC2VR_GAME_DATA` (`-DMC2VR_GAME_DATA=<GAME_DIR>/data`; default empty = overridden stock models and `world` left out, configure says so); set, it passes `--game-data` and the wad DEPENDS on its `*.wad`. `launch.sh` passes it from `launch.conf` when it configures win32 (CMake doesn't read `launch.conf`: that's the launcher's config); an existing build dir needs it once: `cmake -B build/win32 -DMC2VR_GAME_DATA=<GAME_DIR>/data`.
- Generated files only under `build/` (`build/assets/`, `build/data/`), never in `assets/` or `data/`.
- **Deploy:** `launch.sh` builds the target only if the wad is missing, and copies it (`cp -u`) to **`<GAME_DIR>/mc2vr/data/mc2vr.wad`**, never into the game's `data\`. Mounting it is the carrier's job ([asset_pipeline.md](reverse_engineering/asset_pipeline.md#the-mod-package)). After editing assets, build (`cmake --build build/win32`) before launching.

## The tool: `tools/mc2vr_assets/`

The reference implementation; its C++ port (library `src/assets/` + `mc2vr_packager`, byte-identical outputs, not yet used by CMake): [asset_library.md](asset_library.md).

- `formats.py`: UCFX chunk trees, the typed Model data model, blocks and the wad (writer, `WadReader`), the stock round trip. `WadReader.find_file` / `load_model` find a file by name or hex hash through ASET, as the engine does (Q3 block first).
- `gltf.py`: GLB reader (default scene, node transforms applied, POSITION / NORMAL / TEXCOORD_0 / indices / material names).
- `rigid.py`: triangle list → strips, the rigid Model ([Layout](#layout)), `check_geometry`.
- `assets.py`: the asset files (`Assets`: discovery, fragments, `package.toml`), rigid_model materials, asset kinds (`ASSET_KINDS`).
- `inherit.py`: the inheritance resolver ([Inheritance](#inheritance)), kind-independent: layers, deep merge, `remove`, provenance (`Source` per key), the TOML dump.
- `models.py`: the `model` kind ([model](#model)): its schema and the override build. `rigs.py`: records appended to a HIER.
- `templates.py`: the template database `world` (COMP row groups, `flgs`, `UNIQ`, the Name lookup) and the `template` kind ([template](#template)).
- `heads.py`: a character model's draw ranges classified head / seam / body from the skin weights ([Model overrides](#model-overrides)).
- Commands: `build`, `sources`, `script-sources`, `check-scripts` ([mod_scripts.md](mod_scripts.md)), `list` (names + hashes; overrides with their parent and includes), `resolve <asset> --game-data <dir>` ([Provenance](#provenance)), `verify <wad>` (ours or stock), `roundtrip <wad> <block regex>`, `materials <wad> <model>` (a stock model's materials as `[materials.<name>]` tables), `suggest-head <wad> <model>...` (the head-only and shared materials, and `models/<model>.toml`'s content). `--assets <dir>` (before the command) reads another asset directory; default the repo's `assets/`.

## Asset files

```
assets/
  package.toml                  package-wide settings
  models/<name>.toml            kind = "rigid_model", + its .blend source(s)
                                kind = "model" (a stock model overridden)
  rigs/<name>.toml              kind = "model_fragment" (keys models include; not an asset)
  templates/<Name>.toml         kind = "template" (<Name>: the template's Name)
  scripts/<name>.toml           kind = "script", + its .lua source
  <any of these>/<name>.toml    kind = "model_fragment" / "template_fragment"
```

- **One TOML file per asset; the file name (stem) is the asset's engine name** (hashed by the tool): a model's name (a variant family's base name), a script's module name, a template's `Name`. Ours overrides a stock asset of the same name. `kind` is inside the file and must be one its directory holds; the name is not repeated inside (a `name` field is refused; `id` only for a derived template). A name used by two assets (in different categories) is an error. Fragments have no engine name.
- **Paths are relative to the asset file's directory** (`source = "steering_wheel.blend"` in `models/`): an asset and its sources move as a unit. Several assets may share a source (the gun panels' `gun_panel.blend`; `sources` lists each once). Sources of models need distinct file stems (each exports to `build/assets/<stem>.glb`).
- Discovery: `assets/{models,rigs,templates,scripts}/*.toml`, in that category order, each by file name: that is the wad's order (the package block's files: rigid models, then scripts; then one block per overridden stock model, in file order; then the patched `world`'s block). Other files are ignored.
- The files carry no comments (the editor writes them in a canonical form; notes about an asset go into the docs, e.g. the left-out head materials: [head_hiding.md](head_hiding.md#assets)); this note is the schema (the editor's reference). Values are names, not hashes, except where a stock name is unknown: 8 hex digits are accepted wherever a name is (keys and values).
- **Editing:** add an asset = add a file in its category (CMake re-configures on its own); rename = rename the file (the engine name changes: the runtime finds our models by name hash, so keep the names it uses); remove = delete the file (and its sources if unshared). Then `cmake --build build/win32`.

### package.toml

- `block` (default `'blocks\MC2VR\mc2vr_P000_Q3.block'`): the path of the wad's one block for new models and scripts; overridden models get `<dir>\<model>_P000_Q3.block` beside it ([Layout](#layout-mirrors-the-stock-wads)). No other fields.

### rigid_model

```toml
kind = "rigid_model"                 # models/mc2vr_steering_wheel.toml
source = "steering_wheel.blend"      # beside this file → build/assets/steering_wheel.glb
variants = { range = [14, 26], reference = 20 }  # <name>_r14..r26 (suffix default "_r{n}"), uniform scale n / 20

[materials.mc2vr_steering_wheel]     # the key is the material's engine name
blender_material = "steering_wheel"  # the Blender material it is drawn for
shader = "PgDiffFP"
surface = "None"
flags = ["cast_shadow"]
textures = ["global_veh_civilian_interior"]
# or: copy_stock = "CFC6F101", from_model = "9C318A56", wad = "vz.wad"  (build --game-data <GAME_DIR>/data); renamed to the key
```

- `source`: the .blend; all mesh objects of its scene joined into one model per variant. `variants = { range = [lo, hi], reference = r, suffix = "_r{n}" }`: models `<name><suffix>` for n in lo..hi at uniform scale n / r (the source authored at n = r); without it, one model `<name>` at `scale` (default 1).
- **Materials belong to their asset** (`[materials.<name>]`), as the engine's Model carries its own MTRL: a copy of a stock material needs no stock name; only the texture and shader are stock resources, by name. Each Blender material must be some material's `blender_material`; one engine material per model for now (OPEN).
- A material is a serialized PgMaterial: `shader` (required), `surface`, `flags`, `textures`, and the raw fields `colours` (4 RGB: diffuse, specular, ambient, emissive = `materialData[0..3]`), `scalars` (raw words: opacity, specular power, reflection weight, IOR), `v40`, `uv`; defaults: `assets.py` `MATERIAL_DEFAULTS` (the W8's `CFC6F101`: diffuse and ambient white, `cast_shadow`, surface None). Or a copy: `copy_stock = "<material>"`, `from_model = "<model>"`, `wad` (default `vz.wad`), needs `build --game-data`; either way it is named by its key. `materials <wad> <model>` prints a stock model's materials as such tables.
- `flags`: a list of names (`formats.py` `MATERIAL_FLAGS`; meanings: [Material flags](reverse_engineering/asset_pipeline.md#material-flags)), e.g. `["alpha_test", "two_sided", "cast_shadow"]`; `[]` = opaque, no shadow. Integers only for bits no name covers (one entry, e.g. `0x2000`); the list must be what `materials` prints (one name per field, no integer for a named value), else the build names the canonical form. `first_person_hidden` (serialized `0x1000`, runtime `0x8000`) is the mod's own ([head_hiding.md](head_hiding.md)).

### script

```toml
kind = "script"                      # scripts/MrxGuiHudReticle.toml
source = "MrxGuiHudReticle.lua"      # beside this file
```

- The file name is the module name as the scripts import it (case-insensitive: hashed folded), so ours overrides the stock module of that name. Sources, regions and checks: [mod_scripts.md](mod_scripts.md).


## Inheritance

The kinds `model` and `template` (since 2026-12-26). `inherit.py`.

- **One rule: keyed tables are deep-merged, everything else is a leaf.** A table merges key by key (a key a layer sets replaces the value below it; unset keys are inherited), at every level (asset → component → field, asset → material → field). Anything else is a leaf and replaces the value below it whole: numbers, strings, lists that are one value (a vec3, a pose, a material's `flags`, `textures`), and **arrays of rows**: where order is data (a template's multi-row component, whose rows the engine walks in order), the rows are a TOML array of tables (`[[EquipmentDock]]`), and an asset setting it replaces the parent's whole row list, restating the inherited rows it keeps (`resolve` prints them as pasteable `[[…]]` tables). Which keys are tables, row arrays or leaves is fixed by the kind's schema, not by the author.
- **`inherits = "<name>"`** (required): the file's own name = override that stock asset in place; another name = derive a new asset from it (templates only: [template](#template)). The parent is our asset of that name and kind if there is one (so a derived template inherits our override of its parent), else the stock one.
- **`include = ["<dir>/<name>", ...]`**: fragments, layers of keys shared by several assets. **Typed by the kind they merge into:** `kind = "model_fragment"` (any model keys: `materials`, `nodes`) or `"template_fragment"` (components, rows, fields); the kind alone fixes the schema, so a fragment file is understood on its own (an editor opens the right editor, also for an empty one). No content-based sub-typing; no `inherits` / `include` / `remove` / `id` / `wad`. Any category directory may hold one (organisation only; the player gear lives in `rigs/`); including one of the wrong kind is an error.
- **Fragments are validated on their own** at every `build` / `resolve` (`Assets.check_fragments`), included or not: key structure, field names and value types against the target kind's schema; a template_fragment's components and fields against the stock `world` only with `--game-data` (else its table structure). Rules that need a parent (a new node's `parent`) are checked when an asset resolves.
- **Reverse lookup:** `Assets.included_by(<fragment>)` lists the assets including it (for the editor: preview a fragment on one of them); `resolve <dir>/<name>` prints the fragment's own keys and "included by: …".
- **`remove = ["<key path>", ...]`**: inherited keys deleted, TOML dotted-key syntax (`"Stimulus"`, `"Carryable"`, `'materials."DefaultLib.hair"'`). The path must exist at that point (else an error). Not single rows: set the row array without them.
- **Resolution order:** the parent resolved → each include in order → `remove` → the asset's own keys. So a later include overrides an earlier one, the file overrides its includes, and `remove` + re-adding a key replaces it whole.
- **Order:** where order is data it is an array (rows, `include`, `remove`). **Key order in a file carries no meaning:** the loader sorts every table's keys (by code point, as the C++ port's toml++), so reordering keys never changes the output (`assets_compare.sh` builds a key-reversed copy of `assets/`). A resolved table lists inherited keys first, then new ones in sorted order per layer (dumps only). New model nodes get a canonical order ([model](#model)).
- **Writing:** an encoder writes only what a layer above stock set, over the stock bytes; everything else comes through byte-identical.

### Provenance

- Every resolved key remembers the layer that set it (`Source`: `stock <asset>` or the file, e.g. `rigs/player_gear.toml`); a table remembers the layer that created it. Inherited vs overridden is `source` vs the asset's own file (the editor's view).
- `resolve <asset> --game-data <GAME_DIR>/data [--exe <exe>]` (asset: name or `<category>/<name>`) prints the resolved asset as TOML, each key's layer in a trailing comment; row arrays as `[[…]]` tables, pasteable into an asset that restates them. Field and node names come from the exe's strings (default `<data>/../Mercenaries2.exe`, as `tools/tdb_dump.py`), else 8 hex digits; 32-bit stock values print as 8 hex digits.

### model

```toml
kind = "model"                       # models/pmc_hum_mattias.toml: the stock model of that name
inherits = "pmc_hum_mattias"         # its own name: an in-place override
include = ["rigs/player_gear"]
wad = "vz.wad"                       # optional, the default: where the stock model is read from

[materials]                          # the stock model's materials, by name or 8 hex digits
"DefaultLib.hair".flags = ["alpha_test", "two_sided", "cast_shadow", "first_person_hidden"]

[nodes.HP_BeltSecondary]             # a new key: a record appended (its engine name, hashed)
parent = "Bone_Hips"                 # a node of the model (stock or new), by name or 8 hex digits
offset = [0.13, -0.02, 0.12]         # m, model axes, from the parent's rest origin
rotation = [0, 0, 0]                 # XYZ Euler degrees, model axes (optional)
```

- **`[materials.<key>]`**: a stock material's fields, as a rigid_model's (`shader`, `surface`, `flags`, `textures`, `colours`, `scalars`, `v40`, `uv`); a field set replaces the stock one (`flags` is the full list, canonical as `materials` prints it). Every material of that hash is edited. Adding a material: refused (not built).
- **`[nodes.<key>]`**: the stock nodes are in the resolved tree (`parent`, `offset` from the parent's rest origin; informational); setting a field of one is refused (moving stock nodes: OPEN). A new key appends a record ([reverse_engineering/model_hier.md](reverse_engineering/model_hier.md#rules-for-the-toolset), "Append a record"), in **canonical order** (`models.canonical_order`; since 2026-12-26, before: document order): by node name (UTF-8 bytes), except that a record parented to another new record comes after it; each step takes the first remaining record by name whose parent is a stock node or an already appended record (hardpoints are found by name hash, so the indices should carry nothing; the in-game check of the reordered belt records is due: [belt.md](belt.md)). Each record: flag 0, local = its model-space rest × the parent's inverse rest (it follows the parent bone), inverse bind = the inverse of its rest, bbox ±0.01, last in the parent's child chain, INFO node count + 1. `parent` required. Model axes for the player models: +X the character's left, +Y up, +Z forward.
- `remove`: refused for materials and nodes (index remapping not built).
- **Head-hiding check:** `first_person_hidden` added to a material relative to the parent is refused unless only head ranges draw it (`heads.py`): it would cut the body ([Model overrides](#model-overrides)).
- Deriving a new model (`inherits` another name): refused (OPEN).

### template

```toml
kind = "template"                    # templates/Grenade.toml: the stock template whose Name is "Grenade"
inherits = "Grenade"

[[EquipmentDock]]                    # a multi-row component: its rows, in order (the stock Grenade has none)
priority = 1.0                       # the component's field names (hashed, case-folded) or 8 hex digits
RemoteHardpoint = "HP_BeltSecondary"   # 32-bit fields: a number, a name (hashed) or 8 hex digits

# [WeaponThrown]                     a single-row component: its fields
# MaxAmmoReserve = 12
# remove = ["Stimulus"]              a whole component (its flgs bit cleared)
```

- **Components** (top-level keys): any `COMP` of the stock `world`, or a fieldless type of `flgt` (`Carryable`: an empty table = the template has it). A template's resolved components are its `flgs` set.
- **Single-row** components: one table of fields. A row is written iff it is inherited or some field is set (an empty table of a fielded component: the bit only, the reader's defaults).
- **Multi-row** components (some stock template has more than one row of it, or a link component, `info` flag bit 0; computed from the stock data): an array of rows (`[[Pickup]]`), in data order, which is semantic (e.g. EquipmentDock: the first free dock wins, [weapon_attachment.md](reverse_engineering/weapon_attachment.md)). Setting it replaces the inherited rows whole: to change one field of a stock row, restate all rows (`resolve` prints them). `Pickup = []`: the component with no rows.
- A row = its inherited bytes (or zeros for an authored row) with the fields a layer above stock sets written over them. Every byte of every stock row is covered by a field (checked on the stock `world`, 2026-12-26: no non-zero byte outside the schm fields), so a restated row reproduces its stock bytes. Field values are checked against the schm type (bitfields: their width; vec3: 3 numbers; pose: 8).
- Not editable: `Name` (the file name is the Name), `NetCategoryInfo` (2-byte rows its schm offsets don't describe). Fields can't be removed (a row holds every field: set it).
- **Writing an override** (`build_world`): the stock `world` from `<game data>/vz.wad`; only components whose resolved rows differ from the template's current rows are rewritten: its id leaves their groups (a group left empty is dropped), one single-id group `{1, id, row}` per resolved row is appended, COMP `info` row count (= groups) updated; its `flgs` bits follow the resolved component set. Everything else is byte-identical. Packed as `blocks\MC2VR\world_P000_Q3.block`, ASET `{50075B3B, FFFF, FFFF, FFFF, block, 17}`, overriding the stock one ([reverse_engineering/tdb_format.md](reverse_engineering/tdb_format.md#loading-static-2026-12-26)); also `build/assets/world.tdb`.
- **Derived templates** (a file name that isn't a stock Name, `inherits` another; untested live): `id` required, 8 hex digits in `8000F000`..`8FFFFFFF` (negative, above every stock `0x8000xxxx`, max `8000B3C4`). The build adds the id to `UNIQ` and an `flgs` entry, each at its sorted place (both are sorted in the stock data), a `Name` row (the parent's, renamed to the file name) and single-id groups for every resolved component. Overrides are written first, then derived ones. Saves and GUID lookups of a new inventory template: [tdb_format.md](reverse_engineering/tdb_format.md#open).
- Validation (2026-12-26): the stock `world` round-trips byte-identical; [Validation (inheritance)](#validation-inheritance-2026-12-26).

## Model overrides

`kind = "model"` with `inherits` = its own name (since 2026-12-25): the stock Model of that name, read from `<game data>/<wad>` through ASET as the engine finds it (`WadReader.find_file`), resolved and re-serialized under its stock name. Everything but the fields a layer sets comes through byte-identical (the model must round-trip, checked).

- **`first_person_hidden`** on the player models' head materials: authored per model (`models/<model>.toml`; materials by name where recovered ([reverse_engineering/asset_names.md](reverse_engineering/asset_names.md), e.g. `"DefaultLib.hair"`), else by hash; the materials left out as shared are listed in [head_hiding.md](head_hiding.md#assets)), proposed by `suggest-head` (`heads.py`, which prints the file's content: `flags` = the stock flags + `first_person_hidden`): every draw range classified by what it hangs on (rigid: a node under `Bone_Head` = head) or its vertices' bones (skin: any weight on the `Bone_Head` subtree = head vertex; only `Bone_Neck` / `Bone_Chest` / `Bone_{L,R}Shoulder` = seam, the neck's base at y 1.41–1.65 m; anything else = body); a range is head with a head vertex and no body vertex. Coverage: [head_hiding.md](head_hiding.md#assets).
- **Player gear:** each of the 16 player model files includes `rigs/player_gear` (a model_fragment: the one belt record `HP_BeltSecondary`, shared by the secondaries' EquipmentDock rows, [belt.md](belt.md#assets)).
- **Layout:** each overridden model in a block of its own, `blocks\MC2VR\<model>_P000_Q3.block`, one ASET entry `{hash, FFFF, FFFF, FFFF, block, 19}`: as the stock player models (vz.wad: each Model in one Q3-only block, class 19; 14 in their own `pmc_hum_*_P000_Q3` block, mattias and chris in cell blocks `c30690` / `c33209` with their textures), so one costume's override doesn't make the others resident. A stock model with Q0–Q2 blocks is refused (the override would have to mirror them).
- What stays stock: the textures (their own ASET entries, the stock block), the class-34 file of the same hash next to `pmc_hum_mattias` / `pmc_hum_chris` (type `1CF649BB`, unnamed; its own ASET key, hash ^ salt[34]).
- The stock bytes never enter git: `build/assets/<model>.model` and the wad only.
- Validation (2026-12-25): the 16 edited models differ from stock in exactly the listed flag words (140) and the CSUM; `verify` passes; same inputs → byte-identical wad; without game data the wad is byte-identical to the one before stock models. `0x1000` is unset in all 16,161 stock materials (vz.wad, shell.wad, Loading.wad). Records (2026-12-26): only the new node, one sibling link, INFO and the CSUM differ; the record's rest = the parent's rest + offset.
- Live (2026-12-25): the engine loads the overridden `pmc_hum_mattias` over the stock one, although its stock cell block `c30690` is loaded too ([head_hiding.md](head_hiding.md)).

## Axes and units

- **Blender coordinates = engine model coordinates**, metres. The exporter writes glTF (x, y, z) = Blender (x, z, −y); `assets.axes_gltf_to_engine` maps back: engine = (x_gl, −z_gl, y_gl), a rotation, so winding and normals carry over.
- UVs: engine (u, v) = glTF (u, v) = Blender (u, 1 − v).
- Winding: glTF fronts are counter-clockwise (`cross(b−a, c−a)` out); the strips keep it ([Layout](#layout)). A mirroring node transform flips triangles and normals back.

## Layout (mirrors the stock wads)

- One block, `blocks\MC2VR\mc2vr_P000_Q3.block`, holding every new model and script; one ASET entry per model `{hash, FFFF, FFFF, FFFF, 0, 19}` (Q3 only, as Loading.wad's assets). Overridden models each add a block of their own ([Model overrides](#model-overrides)).
- Header page, the stock per-type salt table, INDX / ASET / PTHS (+ the stock marker) at 0x8000, blocks from 0x208000, the INDX words and the `sges` stream exactly as the stock ones ([wad_format.md](reverse_engineering/wad_format.md)). CSUM's count = the most files in one block; its value: ours is a CRC of INDX+ASET+PTHS (meaning unknown).
- Each Model as the stock one-node props without collision (vz.wad `c30001` `E55C541A`, resident2 `58B3F137`): INFO, HIER (one node named after the model, identity), MTRL, SEGM `{0, 0, 1}`, GEOM {INFO, INDX `[0]`, MESH {INFO, PRMG {INFO, STRM, AREA, IBUF, PRMT}}}. INFO as resident2's single-LOD-set props: flags `0x290`, one LOD set, 30.0 / 5.0, LOD masks `(0, 0, 1, 0)`. Each UCFX ends with its CSUM trailer.
- PRMG as the W8's PgDiffFP sub-meshes: stride 20 (position FLOAT16_4 w 1, texcoord FLOAT16_2, normal FLOAT16_4 w 1; no tangent: no normal map), vertex-shader keys `35957B11` / `A9EA4CF7`; one triangle strip with degenerate joins, AREA = a half-float area per strip triangle (0 for degenerates), one PRMT range and its merged copy; sphere and boxes from the full-precision positions.
- Strips (`rigid.stripify`): greedy walks across shared edges, strip triangle k = (s[k], s[k+1], s[k+2]) for even k, (s[k+1], s[k], s[k+2]) for odd k (the stock convention: an even triangle's `cross(b−a, c−a)` faces out); each strip starts on an even position. The build asserts the strip decodes to exactly the source triangles, wound the same.

## Steering wheel family

- Asset file `assets/models/mc2vr_steering_wheel.toml`, source `assets/models/steering_wheel.blend` (first made from the former procedural wheel, at r 20 cm; edit it in Blender): one object, material `steering_wheel`.
- `mc2vr_steering_wheel_r14` … `_r26`: rim radius (the tube's centre line) 0.14–0.26 m in 1 cm steps, the one wheel scaled uniformly (tube, spokes and hub scale with it), since an attached object's pose has no scale. The runtime picks the nearest to the fitted rim radius **by name hash: keep the names**.
- **Axes:** centre at the origin; the wheel plane is XY (flat in Blender); **+Z (Blender up) is the column axis, pointing toward the driver**; +Y is 12 o'clock. Spokes at 3, 6 and 9 o'clock; the hub is dished away from the driver.
- At r 20: rim tube r 1.6 cm (36 × 8 segments), flat spokes 2.8 × 1.0 cm, hub r 4.2 cm, z −4.0 … −1.0 cm, 16 sides with caps: 447 vertices, 660 triangles, 13 KB each.
- Name hashes: r14 `7D58EEA1`, r15 `0355EFFC`, r16 `DD537593`, r17 `FB516636`, r18 `E54F04FD`, r19 `7B4C1F88`, r20 `D0E81F84`, r21 `EAEA8709`, r22 `48E2CC3E`, r23 `6AE5405B`, r24 `68F20928`, r25 `52F4251D`, r26 `D0EC9CB2`.
- **Editing:** open `assets/models/steering_wheel.blend`, keep the axes and the origin at the rim's centre, the rim radius at 20 cm (the variants' reference), the material name (or update the asset file's `blender_material`), UVs inside the material's patch; save, `cmake --build build/win32`. Smooth / flat shading and split normals come through the export.

## Gun panels

- `mc2vr_gun_panel_left` `16786D77` / `mc2vr_gun_panel_right` `45BAF8F6` ([gun_panels.md](gun_panels.md); the runtime names them by hash: keep the names): asset files `assets/models/mc2vr_gun_panel_{left,right}.toml`, one source, `assets/models/gun_panel.blend` (generated by `tools/blender_make_gun_panel.py`; one material `gun_panel`), mapped to a material per model. An 8 × 4 cm quad in XY, centred, front +Z, UVs upright from the front; 4 vertices, 2 triangles.
- Materials `mc2vr_gun_panel_left` / `_right`: PgDiffEmisFP, `alpha_blend` + `premultiplied`, colours diffuse / specular / ambient 0 and emissive 1, textures = the layer's render target twice (`mc2vr_gun_left` `AE06C0F2` / `mc2vr_gun_right` `27BFC069`, registered at runtime by `vr/gui_layer_targets`).

## Material

The W8's stock material `CFC6F101` (stock model `9C318A56`, MTRL entry 3), written out in `models/mc2vr_steering_wheel.toml`; the bytes equal the stock ones (checked with `copy_stock`): PgDiffFP (`343AF931`), flags `cast_shadow` (0x80), surface None (`4FF9F863`), one texture `54255BDB` = `global_veh_civilian_interior` (vz.wad `c39999_P000_Q3`, 512² DXT1; resolved lazily by hash). The W8 draws its own steering wheel rim with it, at UV ≈ (0.87–0.95, 0.06–0.14): a uniform dark grey (~62/255). All our UVs stay inside that patch.

## Validation (static, 2026-12-24)

- Round trip: 4,242 of 4,243 Models in vz.wad's P000_Q3 and P001_Q2 blocks re-serialize byte-identical (`roundtrip vz.wad 'P000_Q3|P001_Q2'`). The exception, `402B00E9` in `c30458-c20674_P001_Q2`, is a GEOM-only Q2 file with 8 zero bytes instead of the CSUM trailer.
- `verify` passes on our wad and on the stock shell.wad / Loading.wad (CSUMs, INDX size and page words, ASET → block); `tools/wad_extract.py` and `tdb_dump.block_files` read ours.
- Against the former procedural wheels (`tools/mc2vr_wad.py`, removed): same 447 vertices / 660 triangles per model, indices 0..446, every triangle front-facing along its normals, all 333 rim normals away from the tube's centre line, UVs inside the patch. At r 20 the positions are identical; normals differ by ≤ 0.021 (Blender's averaged vertex normals vs the analytic ones). The other radii differ by design (uniform scaling: r 14 bbox ±0.151 × z −0.028 … +0.011, r 26 ±0.281 × −0.052 … +0.021). Strips: 802 indices (was 775).
- Build: a fresh configure + `mc2vr_wad` exports and packs; a second build does nothing; touching the .blend re-exports and repacks; touching an asset file re-configures and repacks; adding or removing one re-configures and repacks; touching the tool repacks. Same inputs → byte-identical wad.
- Split of the former single `manifest.toml` into asset files (2026-12-25): the wad holds the same blocks, files and ASET entries, byte for byte, as before (with and without game data); only their order changed, now by file name (`build` from a manifest reordered that way was byte-identical to it).

## Validation (inheritance, 2026-12-26)

- Migration from `patch_model` / `patch_rig` / `patch_template`: the wad and every per-model file are byte-identical to the ones before, with and without `--game-data`; `verify` passes.
- Throwaway asset sets (`--assets`), checked with a per-template `world` diff: a single-row field (`[WeaponThrown] MaxAmmoReserve`), a stock row's field (`[Pickup.0] Radius`), a removed row (`Label.1`; both since expressed as restated row arrays, byte-identical: [asset_library.md](asset_library.md#validation)), a removed component (`Stimulus`: id out of its shared group, flgs bit cleared), include order (a later fragment wins, the file wins over both, `remove` deletes a fragment's row) change only that template's rows and bits; a derived template (inheriting our override) adds UNIQ / flgs at their sorted places, a Name row and one group per component, nothing else. Model: a fragment's record + a second one parented to it, a material's `textures` and `flags`: only those differ. Bad components, fields, values, row keys, remove paths, include paths, kinds and the head-hiding check fail with the file and key path.

## OPEN

- **Model overrides, geometry edits:** drop the car's static steering wheel (not a SEGM entry or range of its own: triangles inside the body's interior range, so an IBUF edit; and cars are Q3 + Q2 split models, which the `model` kind refuses today: [reverse_engineering/model_hier.md](reverse_engineering/model_hier.md#rules-for-the-toolset)); add bones (same note); split a shared head/body material so the head ranges reference a material of their own ([head_hiding.md](head_hiding.md#assets)). Material fields and appended records are built ([model](#model)).
- **Inheritance, not built:** removing or adding model materials and removing nodes (index remapping: SEGM, SKIN palettes, PHY2); moving a stock node (a stock rest rotation has no exact Euler form in the stock layer; children and bones' inverse binds need a rule); deriving a new model from a stock one (`inherits` another name: the repack under a new name and its ASET/streaming are unchecked); new templates from scratch (no parent); fragments including fragments.
- **Derived templates live:** built and statically checked only ([template](#template)): whether the engine accepts a new id (UNIQ's reader, [tdb_format.md](reverse_engineering/tdb_format.md#open)) and spawns it; editing link-component rows (child template ids, as 8 hex digits) is pure data but untested live.
- Several engine materials per model (one PRMT range each; the merged list's rule unread), several nodes, LODs.
- Live: whether a Q3-only model with empty Q0–Q2 slots streams, whether the CSUM value is checked anywhere.
- Flags `0x290` (props/cells) vs `0x90` (vehicles) for an attached model: no reader of the bits traced.
- The vertex-shader keys' names (copied, not derived).
