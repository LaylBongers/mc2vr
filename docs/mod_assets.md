# Mod assets: `mc2vr.wad`

The mod's own wad: new models in the engine's own formats, laid out as the original pipeline exports them, built from source assets in `assets/` (no game data needed), plus opt-in overrides of stock models and templates ([Inheritance](#inheritance)), our versions of stock scripts ([mod_scripts.md](mod_scripts.md)). Pipeline since 2026-12-24. Formats: [reverse_engineering/asset_pipeline.md](reverse_engineering/asset_pipeline.md), [reverse_engineering/wad_format.md](reverse_engineering/wad_format.md). First user: the visible steering wheel ([vehicle_first_person.md](vehicle_first_person.md#wheel)).

## Pipeline

- **Sources** (`assets/`, committed): one TOML file per asset, `assets/<category>/[<folder>/…]<name>.toml` (what a .blend can't hold), next to its sources (`*.blend` authored in Blender, `*.lua`), and `assets/package.toml` ([Asset files](#asset-files)).
- **Step A, export:** `blender -b --factory-startup <x.blend> --python tools/blender_export_gltf.py -- build/assets/<x>.glb`: Blender's built-in glTF exporter, standard +Y-up glTF; options this Blender doesn't know are skipped.
- **Step B, convert + pack:** `mc2vr_packager build [--game-data <GAME_DIR>/data]` ([The packager](#the-packager-mc2vr_packager)): asset files + `.glb` → `build/assets/<model>.model` (one UCFX Model each) + `build/data/mc2vr.wad`. Deterministic, byte for byte across platforms. Overridden stock models (`model`) and the patched `world` (`template`) only with `--game-data`, else left out with a message.
- **CMake** (top-level `CMakeLists.txt`, win32 configure; target `mc2vr_wad`, in `ALL`): one custom command per .blend (DEPENDS the .blend and the export script), one for the wad (DEPENDS the asset files, the .glbs, the compiled scripts, the packager executable). The packager is built natively by the win32 configure itself ([build.md](build.md#asset-packager)). The asset files are globbed (`assets/*.toml`, `assets/{components,models,rigs,templates,scripts}/**/*.toml` recursively, `CONFIGURE_DEPENDS`: adding or removing one re-configures) and each is a configure dependency (they name the sources: `mc2vr_packager sources` / `script-sources`, run at configure time); the configure writes the list to `<build>/mc2vr_asset_files.txt` only when it changes, and the wad DEPENDS on it, so a removed asset repacks. Blender is required at configure (`find_program`; `-DBLENDER_EXECUTABLE=` to point at one). **Game data is opt-in:** cache variable `MC2VR_GAME_DATA` (`-DMC2VR_GAME_DATA=<GAME_DIR>/data`; default empty = overridden stock models and `world` left out, configure says so); set, it passes `--game-data` and the wad DEPENDS on its `*.wad`. `launch.sh` passes it from `launch.conf` when it configures win32 (CMake doesn't read `launch.conf`: that's the launcher's config); an existing build dir needs it once: `cmake -B build/win32 -DMC2VR_GAME_DATA=<GAME_DIR>/data`.
- Generated files only under `build/` (`build/assets/`, `build/data/`), never in `assets/` or `data/`.
- **Deploy:** `launch.sh` builds `build/win32` incrementally on every launch (the wad target included, so edited assets are repacked) and copies the wad (`cp -u`) to **`<GAME_DIR>/mc2vr/data/mc2vr.wad`**, never into the game's `data\`. Mounting it is the carrier's job ([asset_pipeline.md](reverse_engineering/asset_pipeline.md#the-mod-package)).

## The packager: `mc2vr_packager`

The library `src/assets/` and its CLI `src/packager/` ([asset_library.md](asset_library.md): modules, data model, build). The win32 build's copy is `build/win32/host/bin/mc2vr_packager`; a standalone one: `cmake -S src/assets -B build/host`.

- Commands: `build`, `sources`, `script-sources`, `list` (names + hashes; overrides with their parent and includes), `resolve <asset> --game-data <dir>` ([Provenance](#provenance)), `verify <wad>` (ours or stock: header, INDX, every UCFX CSUM, every Model's re-serialization, every filled ASET slot's block holding the file), `roundtrip <wad> <block regex>` (re-serializes stock Models: 4,242 of vz.wad's 4,243 in P000_Q3 / P001_Q2 come back byte-identical; `402B00E9`, a GEOM-only Q2 file, has 8 zero bytes instead of the CSUM trailer), `materials <wad> <model>` (a stock model's materials as `[materials.<name>]` tables), `suggest-head <wad> <model>...` (the head-only and shared materials, and `models/<model>.toml`'s content). `--assets <dir>` (before the command) reads another asset directory; default the repo's `assets/`.
- A stock model or file is found by name or hex hash through ASET, as the engine does (Q3 block first).

## Asset files

```
assets/
  package.toml                  package-wide settings
  components/<Name>.toml        kind = "component" (a VR component's definition: VR components)
  models/<name>.toml            kind = "rigid_model", + its .blend source(s)
                                kind = "model" (a stock model overridden)
  rigs/<name>.toml              kind = "model_fragment" (keys models include; not an asset)
  templates/<Name>.toml         kind = "template" (<Name>: the template's Name)
  scripts/<name>.toml           kind = "script", + its .lua source
  <any of these>/<name>.toml    kind = "model_fragment" / "template_fragment"
  <any of these>/<folder>/…     the same kinds as the category (organisation only)
  models/vehicles/, templates/vehicles/   the vehicle model and template overrides (seed: fit-seats, Bootstrap generators)
  templates/weapons/            the gun template overrides (seed: fit-weapons)
  models/vehicle_interior/, templates/vehicle_interior/   hand-made vehicle interior parts (Steering wheels)
```

- **One TOML file per asset; the file name (stem) is the asset's engine name** (hashed by the tool): a model's name, a script's module name, a template's `Name`. Ours overrides a stock asset of the same name. `kind` is inside the file and must be one its category holds (a subfolder holds its category's kinds: folders are organisation, the kind alone decides the schema); the name is not repeated inside (a `name` field is refused; `id` only for a new template: derived or from scratch). A name used by two assets (in any folders or categories) is an error. Fragments have no engine name: one is named by its path without `.toml` (`rigs/player_gear`). A name holding a character a file name can't (on Linux or Windows: `/ \ : * ? " < > |`, control characters) is escaped as `%XX` (two hex digits), `%` itself too: `templates/vehicles/ESV%2FEXT.toml` is the template `ESV/EXT`; `assets::file_stem_of` / `name_of_stem` (`src/assets/assets.hpp`) encode and decode it, used by discovery (an asset's name is its decoded stem), the generators and the editor's new assets and overrides. A fragment's path isn't decoded (it names the file).
- **Paths are relative to the asset file's directory** (`source = "steering_wheel.blend"` in `models/vehicle_interior/`): an asset and its sources move as a unit. Several assets may share a source (the wheels' `steering_wheel.blend`; `sources` lists each once). Sources of models need distinct file stems (each exports to `build/assets/<stem>.glb`).
- Discovery: `assets/{components,models,rigs,templates,scripts}/**/*.toml`, in that category order; within a category a folder's own files by name, then its subfolders by name, each the same way (hidden ones skipped): that is the wad's order (the package block's files: rigid models, then scripts; then one block per overridden stock model, in file order (a split model: its Q3 block, then its Q2..Q0 blocks); then the patched `world`'s block). Other files are ignored.
- The files are kept in the canonical form the editor writes ([editor.md](editor.md#canonical-form)): `mc2vr_packager --assets assets format` rewrites them, `format --check` lists the ones that aren't; hand edits are fine. They carry no comments (notes about an asset go into the docs, e.g. the left-out head materials: [head_hiding.md](head_hiding.md#assets)); this note is the schema (the editor's reference). Values are names, not hashes, except where a stock name is unknown: 8 hex digits are accepted wherever a name is (keys and values).
- <a id="identifiers"></a>**Identifiers:** a name hashed by the tool is `hash_of` (`src/assets/common.hpp`): 8 hex digits are the hash itself, anything else its `name_hash`. So a hash-named file (`models/9F5A4DB7.toml`, an unnamed stock model) and the same model by name are one asset: file names (rigid models, overrides: their ASET key and block file), `inherits`, node keys and `parent`, material keys, 32-bit field values and component field keys all go through it; `same_name(kind, a, b)` compares two names so (`Assets::find`, the one-name-one-asset check, `inherits` = its own name, the editor's `override_of`). Exceptions: a template's `Name` is compared as a string (there 8 hex digits are a template id, not a hash: link `child`, `template_ref`); a script's module name is `name_hash`ed as the engine hashes an import, hex digits included. A real engine name that is itself 8 hex digits can't be written (read as a hash); none is known (`names.txt` has none), and `NameTable::add` ignores 8-hex text.
- **Editing:** add an asset = add a file in its category or a subfolder of it (CMake re-configures on its own); rename = rename the file (the engine name changes: the runtime finds our models by name hash, so keep the names it uses); remove = delete the file (and its sources if unshared). Then `cmake --build build/win32`.

### package.toml

- `block` (default `'blocks\MC2VR\mc2vr_P000_Q3.block'`): the path of the wad's one block for new models and scripts; overridden models get `<dir>\<model>_P000_Q3.block` beside it (a split model also `<dir>\<model>_P00<3−q>_Q<q>.block` per higher-quality slot: [Model overrides](#model-overrides)). No other fields.

### rigid_model

```toml
kind = "rigid_model"                 # models/vehicle_interior/mc2vr_steering_wheel_r18.toml
source = "steering_wheel.blend"      # beside this file → build/assets/steering_wheel.glb
scale = 0.9                          # uniform, applied at import: the mesh and the [nodes.*] offsets (default 1)

[materials.mc2vr_steering_wheel]     # the key is the material's engine name
blender_material = "steering_wheel"  # the Blender material it is drawn for
shader = "PgDiffFP"
surface = "None"
flags = ["cast_shadow"]
textures = ["global_veh_civilian_interior"]
# or: copy_stock = "CFC6F101", from_model = "9C318A56", wad = "vz.wad"  (build --game-data <GAME_DIR>/data); renamed to the key

[nodes.HP_VR_Rim]                    # a hardpoint appended to the model's HIER
offset = [0.2, 0.0, 0.0]             # source units (m before `scale`); rotation = XYZ Euler deg; parent optional
```

- `source`: the .blend; all mesh objects of its scene joined into one model `<name>`. `scale` (positive, default 1): a uniform scale applied at import, so one source serves several sizes, one asset file each. Top-level keys: `kind`, `source`, `scale`, `materials`, `nodes`; any other is an error.
- **`[nodes.<name>]`** (since 2026-12-27): hardpoints appended to the built model's HIER as a [model override](#model)'s new nodes are (`rigs::append_hardpoints`: flag 0, inverse bind, bbox ±0.01, INFO node count), each with `offset` / `rotation` (default 0) and an optional `parent`: omitted (or the asset's own name) = the model's one node, named after the asset; otherwise another of the file's hardpoints (appended after it). The offsets are scaled by `scale`, so a point on the mesh stays on it (the editor's gizmo moves them in model units and writes source units). No other keys. Built by `build_rigid` (`src/assets/assets.cpp`) for the package and the editor's view.
- **Materials belong to their asset** (`[materials.<name>]`), as the engine's Model carries its own MTRL: a copy of a stock material needs no stock name; only the texture and shader are stock resources, by name. Each Blender material must be some material's `blender_material`; a model may use several engine materials (packed in sorted key order, one PRMT range each).
- A material is a serialized PgMaterial: `shader` (required), `surface`, `flags`, `textures`, and the raw fields `colours` (4 RGB: diffuse, specular, ambient, emissive = `materialData[0..3]`), `scalars` (raw words: opacity, specular power, reflection weight, IOR), `v40`, `uv`; defaults in `src/assets/assets.cpp` (the W8's `CFC6F101`: diffuse and ambient white, `cast_shadow`, surface None). Or a copy: `copy_stock = "<material>"`, `from_model = "<model>"`, `wad` (default `vz.wad`), needs `build --game-data`; either way it is named by its key. `materials <wad> <model>` prints a stock model's materials as such tables.
- `flags`: a list of names (`src/assets/model.cpp` `MATERIAL_FLAGS`; meanings: [Material flags](reverse_engineering/asset_pipeline.md#material-flags)), e.g. `["alpha_test", "two_sided", "cast_shadow"]`; `[]` = opaque, no shadow. Integers only for bits no name covers (one entry, e.g. `0x2000`); the list must be what `materials` prints (one name per field, no integer for a named value), else the build names the canonical form. `first_person_hidden` (serialized `0x1000`, runtime `0x8000`) is the mod's own ([head_hiding.md](head_hiding.md)).

### script

```toml
kind = "script"                      # scripts/MrxGuiHudReticle.toml
source = "MrxGuiHudReticle.lua"      # beside this file
```

- The file name is the module name as the scripts import it (case-insensitive: hashed folded), so ours overrides the stock module of that name. Workflow and modules: [mod_scripts.md](mod_scripts.md).


## Inheritance

The kinds `model` and `template` (since 2026-12-26). `src/assets/inherit.cpp`.

- **One rule: keyed tables are deep-merged, everything else is a leaf.** A table merges key by key (a key a layer sets replaces the value below it; unset keys are inherited), at every level (asset → component → field, asset → material → field). Anything else is a leaf and replaces the value below it whole: numbers, strings, lists that are one value (a vec3, a pose, a material's `flags`, `textures`), and **arrays of rows**: where order is data (a template's multi-row component, whose rows the engine walks in order), the rows are a TOML array of tables (`[[EquipmentDock]]`), and an asset setting it replaces the parent's whole row list, restating the inherited rows it keeps (`resolve` prints them as pasteable `[[…]]` tables). Which keys are tables, row arrays or leaves is fixed by the kind's schema, not by the author.
- **`inherits = "<name>"`** (required, but for a template from scratch): the file's own name = override that stock asset in place; another name = derive a new asset from it (templates only: [template](#template)); none = a new template from scratch, resolved from nothing (its includes and own keys; `remove` refused). The parent is our asset of that name and kind if there is one (so a derived template inherits our override of its parent), else the stock one.
- **`include = ["<dir>/<name>", ...]`**: fragments, layers of keys shared by several assets. **Typed by the kind they merge into:** `kind = "model_fragment"` (any model keys: `materials`, `nodes`) or `"template_fragment"` (components, rows, fields); the kind alone fixes the schema, so a fragment file is understood on its own (an editor opens the right editor, also for an empty one). No content-based sub-typing; no `inherits` / `include` / `remove` / `id` / `wad`. Any category directory may hold one (organisation only; the player gear lives in `rigs/`); including one of the wrong kind is an error.
- **Fragments are validated on their own** at every `build` / `resolve` (`Assets.check_fragments`), included or not: key structure, field names and value types against the target kind's schema; a template_fragment's components and fields against the stock `world` only with `--game-data` (else its table structure). Rules that need a parent (a new node's `parent`) are checked when an asset resolves.
- **Reverse lookup:** `Assets.included_by(<fragment>)` lists the assets including it (for the editor: preview a fragment on one of them); `resolve <dir>/<name>` prints the fragment's own keys and "included by: …".
- **`remove = ["<key path>", ...]`**: inherited keys deleted, TOML dotted-key syntax (`"Stimulus"`, `"Carryable"`, `'materials."DefaultLib.hair"'`). The path must exist at that point (else an error). Not single rows: set the row array without them.
- **Resolution order:** the parent resolved → each include in order → `remove` → the asset's own keys. So a later include overrides an earlier one, the file overrides its includes, and `remove` + re-adding a key replaces it whole.
- **Order:** where order is data it is an array (rows, `include`, `remove`). **Key order in a file carries no meaning:** the loader sorts every table's keys (by code point: toml++'s sorted tables), so reordering keys never changes the output. A resolved table lists inherited keys first, then new ones in sorted order per layer (dumps only). New model nodes get a canonical order ([model](#model)).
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

[nodes.HP_VR_Secondary]             # a new key: a hardpoint appended (its engine name, hashed)
parent = "Bone_Hips"                 # a node of the model (stock or new), by name or 8 hex digits
offset = [0.13, -0.02, 0.12]         # m, model axes, from the parent's rest origin
rotation = [0, 0, 0]                 # XYZ Euler degrees, model axes (optional)
```

- **`[materials.<key>]`**: a stock material's fields, as a rigid_model's (`shader`, `surface`, `flags`, `textures`, `colours`, `scalars`, `v40`, `uv`); a field set replaces the stock one (`flags` is the full list, canonical as `materials` prints it). Every material of that hash is edited. Adding a material: refused (not built).
- **`[nodes.<key>]`**: the stock nodes are in the resolved tree (`parent`, `offset` from the parent's rest origin; informational); setting a field of one is refused (moving stock nodes: OPEN). A new key appends a hardpoint ([reverse_engineering/model_hier.md](reverse_engineering/model_hier.md#rules-for-the-toolset), "Append a hardpoint"), in **canonical order** (`models.canonical_order`; since 2026-12-26, before: document order): by node name (UTF-8 bytes), except that a hardpoint parented to another new hardpoint comes after it; each step takes the first remaining hardpoint by name whose parent is a stock node or an already appended hardpoint (hardpoints are found by name hash, so the indices should carry nothing; the in-game check of the reordered slot hardpoints is due: [secondary_slot.md](secondary_slot.md)). Each hardpoint: flag 0, local = its model-space rest × the parent's inverse rest (it follows the parent bone), inverse bind = the inverse of its rest, bbox ±0.01, last in the parent's child chain, INFO node count + 1. `parent` required. Model axes for the player models: +X the character's left, +Y up, +Z forward.
- `remove`: refused for materials and nodes (index remapping not built).
- **Head-hiding check:** `first_person_hidden` added to a material relative to the parent is refused unless only head ranges draw it (`src/assets/heads.cpp`): it would cut the body ([Model overrides](#model-overrides)).
- Deriving a new model (`inherits` another name): refused (OPEN).

### template

```toml
kind = "template"                    # templates/Grenade.toml: the stock template whose Name is "Grenade"
inherits = "Grenade"

[[EquipmentDock]]                    # a multi-row component: its rows, in order (the stock Grenade has none)
priority = 1.0                       # the component's field names (hashed, case-folded) or 8 hex digits
RemoteHardpoint = "HP_VR_Secondary"   # 32-bit fields: a number, a name (hashed) or 8 hex digits

# [[PhysicalLink]]                   a link component: each row names its child template
# child = "MC2VR Steering Wheel r18" a template's Name (ours or stock) or its id (8 hex digits)
# Hardpoint = "HP_VR_SteeringWheel"
# position = [0, 0, 0, 0, 0, 0, 0, 1]

# [WeaponThrown]                     a single-row component: its fields
# MaxAmmoReserve = 12
# remove = ["Stimulus"]              a whole component (its flgs bit cleared)
```

- **Components** (top-level keys): any `COMP` of the stock `world`, one of the mod's own ([VR components](#vr-components)), or a fieldless type of `flgt` (`Carryable`: an empty table = the template has it). A template's resolved components are its `flgs` set.
- **Single-row** components: one table of fields. A row is written iff it is inherited or some field is set (an empty table of a fielded component: the bit only, the reader's defaults).
- **Multi-row** components (some stock template has more than one row of it, or a link component, `info` flag bit 0; computed from the stock data): an array of rows (`[[Pickup]]`), in data order, which is semantic (e.g. EquipmentDock: the first free dock wins, [weapon_attachment.md](reverse_engineering/weapon_attachment.md)). Setting it replaces the inherited rows whole: to change one field of a stock row, restate all rows (`resolve` prints them). `Pickup = []`: the component with no rows.
- A row = its inherited bytes (or zeros for an authored row) with the fields a layer above stock sets written over them. Every byte of every stock row is covered by a field (checked on the stock `world`, 2026-12-26: no non-zero byte outside the schm fields), so a restated row reproduces its stock bytes. Field values are checked against the schm type (bitfields: their width; vec3: 3 numbers; pose: 8).
- **Link components** (`info` flag bit 0: `PhysicalLink`, `EquipmentLink`, `SeatLink`, `EntranceLink`, `RiderLink`, `Relationship`): multi-row like the others; the child template is the row's field `child` (the unnamed schm field `54704554` at offset 0, [tdb_format.md](reverse_engineering/tdb_format.md#link-rows); `"54704554"` names it too). Its value: 8 hex digits (the template id; `resolve` prints stock rows so) or a template's Name, written as its id: our derived template of that name (its `id`), else the one stock template of it (a Name several stock templates share is refused: name it by id). `Assets`-wide lookup: `template_ref` (`src/assets/templates.cpp`). Rows are written as any other (the template's `flgs` bit set if the component is new to it).
- Not editable: `Name` (the file name is the Name), `NetCategoryInfo` (2-byte rows its schm offsets don't describe). Fields can't be removed (a row holds every field: set it).
- **Writing an override** (`build_world`): the stock `world` from `<game data>/vz.wad`; only components whose resolved rows differ from the template's current rows are rewritten: its id leaves their groups (a group left empty is dropped), one single-id group `{1, id, row}` per resolved row is appended, COMP `info` row count (= groups) updated; its `flgs` bits follow the resolved component set. Everything else is byte-identical. Packed as `blocks\MC2VR\world_P000_Q3.block`, ASET `{50075B3B, FFFF, FFFF, FFFF, block, 17}`, overriding the stock one ([reverse_engineering/tdb_format.md](reverse_engineering/tdb_format.md#loading-static-2026-12-26)); also `build/assets/world.tdb`.
- **New templates** (a file name that isn't a stock Name; derived = `inherits` another, spawned in game 2026-12-27; from scratch = no `inherits`): `id` required, 8 hex digits in `8000F000`..`8FFFFFFF` (`NEW_TEMPLATE_IDS`, `src/assets/templates.hpp`: negative, above every stock `0x8000xxxx`, max `8000B3C4`); the editor's New asset takes the first free one. A derived template may inherit another new one (our asset of that name; the wheel size templates inherit the wheel base). The build adds the id to `UNIQ` and an `flgs` entry, each at its sorted place (both are sorted in the stock data), a `Name` row (the parent's renamed to the file name; from scratch, or derived from a template from scratch: built from the `Name` schm, the string and a zero byte, the second field's value on every stock template but the faction-like ones) and single-id groups for every resolved component; the `flgs` entry holds exactly the resolved components (from scratch: the listed ones). Overrides are written first, then new ones. Saves and GUID lookups of a new inventory template: [tdb_format.md](reverse_engineering/tdb_format.md#open).

### VR components

Since 2026-12-27: template components of the mod's own, so VR behaviour attaches to templates as the engine's own components do (the carrier registers a store and a reader for each: [reverse_engineering/component_stores.md](reverse_engineering/component_stores.md#our-components)).

- **Defined as assets** (since 2026-12-27; `kind = "component"`, `assets/components/<Name>.toml`, the file name the component's name), as the engine's own components were most likely data in Pandemic's content tools: the exported `world` carries a `schm` per component and the code reads it by field name ([reverse_engineering/component_stores.md](reverse_engineering/component_stores.md#readers)). The toolchain writes the `schm` from the definition; the carrier keeps its own row structs, field names and defaults and reads by name ([reverse_engineering/component_stores.md](reverse_engineering/component_stores.md#our-components)); nothing is shared between the two but the packaged data. The row layout and `info` version are the asset library's own (`World::add_mod_components`: the fields in file order, 4 bytes each; version 1, any nonzero: no expected version is registered, so the loader takes the by-name path).
- **The `component` schema** (`src/assets/components.hpp`, checked at discovery): `doc` (optional text) and `[[fields]]`, an array in row order, each `{name, type, default, values, doc}`:

| `type` | schm type | `default` / value | editor |
|---|---|---|---|
| `int` | 5 | a 32-bit integer | Int |
| `bool` | 5 | `0` / `1` (or `true` / `false`) | Bool |
| `enum` | 5 | an integer `values` names, or the name; `values = { Wheel = 0, Handlebars = 1 }` (enum only) | Enum |
| `hash` | 6 | a name (hashed) or 8 hex digits | the [reference table](editor.md#references) (a `*Hardpoint*` field: a node picker) |
| `float` | 7 | a number | Float |

  `component_defs(assets)` lists the definitions in name order, the order the world lists them; `ComponentDef::check` checks a template's value of a field (an enum's name is written as its value).
- **Authored like a stock component:** `[VrSeat]` with its fields, checked against the definition (`HasHips = 1`; a hash field takes a name, hashed: `RimHardpoint = "HP_VR_Rim"`; an enum its value or name). A new row starts from the defined defaults (not zeros), so an omitted field reads in the world as the carrier's reader would default it, and an empty `[VrSteeringWheel]` is a row of defaults. Single-row (no stock template has rows of it, so none is multi-row). `resolve`, the editor (fields typed by the definition, the unset ones shown at their defaults, its Add component… list: [editor.md](editor.md#field-types)) and `format` treat it as any other.
- **In the world** (`World(data, component_defs(assets))`; `World(data, {})` only for the stock round-trip check): each defined type not in the data becomes a `COMP` after the last stock one (`info` {name, name hash, version 1, rows, flags 0}, `schm` {type, field name hash, 0, offset} per field, no rows) and an `flgt` entry `{hash, name}` after the 215 stock ones (before the chunk's trailing u32, [reverse_engineering/tdb_format.md](reverse_engineering/tdb_format.md#ucfx)), its bit = its index (in discovery order, by file name: 215 `VrDisplay`, 216 `VrSeat`, 217 `VrSteeringWheel`, 218 `VrWeapon`). So the patched `world` always holds them; templates' rows and `flgs` bits are written as for a stock component.
- **Types:**

| component | on | fields | read by |
|---|---|---|---|
| `VrDisplay` (20 B) | a diegetic VR display prop template (e.g. `MC2VR PDA`, `Satellite Designator`) | `ScreenHardpoint` (hash, default `HP_VR_Screen`): hardpoint on the prop's own model at the screen face centre (+X right, +Y up, +Z out of screen); `GripHardpoint` (hash, default `HP_VR_Grip`): hardpoint on the prop's own model aligned onto the holder's hand hardpoint (its inverse rest is the local attach pose); `ScreenWidth` / `ScreenHeight` (float, defaults 0.192 / 0.108): physical screen dimensions in metres; `Interactive` (bool, default 1): whether `vr/ui_pointer` can aim at and click on the display | `vr/vr_display` for the handheld PDA ([menus.md](menus.md#handheld-pda)) and satellite designator ([satellite_designator.md](satellite_designator.md)) |
| `VrSeat` (4 B) | a seat template (a `SeatLink` child) | `HasHips` (bool, default 1): the marker that the seat has VR seating: nonzero = the vehicles seating it carry the seat's hips as their model's hardpoint `HP_VR_SeatHips_<seat hardpoint hash, 8 upper-case hex digits>` (a naming convention of the model data, implemented once on each side: `seat_fit::seat_hips_name`, the carrier's `seat_view`), parented to the seat hardpoint, its origin the seated pelvis; 0 = as without the row. Until 2026-12-27 a `HipsHardpoint` (u32) naming one hardpoint per model | the seat view ([vehicle_first_person.md](vehicle_first_person.md#the-view-as-the-engines-own-in-car-view)) |
| `VrSteeringWheel` (12 B) | a steering control template (a `PhysicalLink` child on `HP_VR_SteeringWheel`) | `RimHardpoint` (hash, default `HP_VR_Rim`): a hardpoint on the control's own model, 3 o'clock on the rim's centre line, its XY distance from the origin the rim radius; `LockAngle` (float, default 90): degrees each way to full lock; `ControlType` (enum, default 0): `Wheel` 0, `Handlebars` 1 | the wheel ([vehicle_first_person.md](vehicle_first_person.md#wheel)); `fit-seats` (which templates are controls, their radius and kind) |
| `VrWeapon` (12 B) | a gun template (an `Equipment` template) | `OneHanded` (bool, default 0): nonzero = no two-handed support grip; `SupportStart` / `SupportEnd` (float, defaults 0.30 / 0.85): the barrel segment a support hand grips, fractions of grip → muzzle. The fixed foregrip point stays the engine's own `Equipment.OffhandEquipLocalHardpoint` | the two-handed grip and through it the scatter range ([weapons.md](weapons.md#two-handed-grip-phase-b-built-2026-12-22-not-live-verified)); every slot gun has a row (the defaults are new rows' starting values); a gun without one is a data error: no two-handed grip, logged |

- Today's rows: `VrDisplay` on `MC2VR PDA` and `Satellite Designator` (2 rows, [Handheld PDA](#handheld-pda)); `VrSeat` on 98 seat templates, first written by `fit-seats` ([Bootstrap generators](#bootstrap-generators)); `VrSteeringWheel` on the hand-made wheel base (inherited by the 10 size templates: 11 rows, [Steering wheels](#steering-wheels)); `VrWeapon` on the 73 slot-gun templates (Equipment Type 0; `OneHanded = 1` on the 14 Pistol-class ones, the defaults written out on the rest), first written by `fit-weapons`.

## Model overrides

`kind = "model"` with `inherits` = its own name (since 2026-12-25): the stock Model of that name, read from `<game data>/<wad>` through ASET as the engine finds it (`WadReader.find_file`), resolved and re-serialized under its stock name. Everything but the fields a layer sets comes through byte-identical (the model must round-trip, checked).

- **`first_person_hidden`** on the player models' head materials: authored per model (`models/<model>.toml`; materials by name where recovered ([reverse_engineering/asset_names.md](reverse_engineering/asset_names.md), e.g. `"DefaultLib.hair"`), else by hash; the materials left out as shared are listed in [head_hiding.md](head_hiding.md#assets)), proposed by `suggest-head` (`src/assets/heads.cpp`, which prints the file's content: `flags` = the stock flags + `first_person_hidden`): every draw range classified by what it hangs on (rigid: a node under `Bone_Head` = head) or its vertices' bones (skin: any weight on the `Bone_Head` subtree = head vertex; only `Bone_Neck` / `Bone_Chest` / `Bone_{L,R}Shoulder` = seam, the neck's base at y 1.41–1.65 m; anything else = body); a range is head with a head vertex and no body vertex. Coverage: [head_hiding.md](head_hiding.md#assets).
- **Player gear:** each of the 16 player model files includes `rigs/player_gear` (a model_fragment: the body slots' hardpoints, `HP_VR_Secondary` shared by the secondaries' EquipmentDock rows, `HP_VR_Support` for the support slot's display, [body_slots.md](body_slots.md#the-slot)).
- **Layout:** each overridden model in a block of its own, `blocks\MC2VR\<model>_P000_Q3.block`, one ASET entry `{hash, FFFF, FFFF, FFFF, block, 19}`: as the stock player models (vz.wad: each Model in one Q3-only block, class 19; 14 in their own `pmc_hum_*_P000_Q3` block, mattias and chris in cell blocks `c30690` / `c33209` with their textures), so one costume's override doesn't make the others resident.
- **Split models** (cars: stock Q2 + Q3, or Q1 + Q2 + Q3; since 2026-12-27; [reverse_engineering/model_hier.md](reverse_engineering/model_hier.md), "Overriding a split model"): the Q3 block holds our patched base file (INFO / HIER / MTRL / SEGM / … and the Q3 part of GEOM; appended hardpoints and material edits land here), and for each higher-quality slot the stock model fills, a block of ours `blocks\MC2VR\<model>_P00<3−q>_Q<q>.block` (INDX P index 3 − q, as stock) holding a byte copy of the stock Q<q> file (same name and type hash; its GEOM-only meshes need nothing from the edits). One ASET entry names them all in the stock slots, e.g. the W8 `{9C318A56, FFFF, FFFF, our Q2 block, our Q3 block, 19}`. Refused unless the stock model has one ASET entry filling a run of slots ending at Q3, each block holding the file (every stock model). Checked statically on the W8 with one appended hardpoint (`verify` passes; the Q2 file byte-identical to stock; the Q3 file differs in INFO, HIER and the CSUM only); live: the Phoenix (racing) streams its LOD0 body from our blocks (2026-12-27, [vehicle_first_person.md](vehicle_first_person.md#wheel)).
- What stays stock: the textures (their own ASET entries, the stock block), the class-34 file of the same hash next to `pmc_hum_mattias` / `pmc_hum_chris` (type `1CF649BB`, unnamed; its own ASET key, hash ^ salt[34]).
- The stock bytes never enter git: `build/assets/<model>.model` and the wad only.
- `0x1000` is unset in all 16,161 stock materials (vz.wad, shell.wad, Loading.wad). An appended hardpoint's rest = the parent's rest + offset.
- Live (2026-12-25): the engine loads the overridden `pmc_hum_mattias` over the stock one, although its stock cell block `c30690` is loaded too ([head_hiding.md](head_hiding.md)).

## Bootstrap generators

`mc2vr_packager fit-seats` (the vehicles' seat placements: the VR steering wheels and the seated hips, [vehicle_first_person.md](vehicle_first_person.md#generated-placements)) and `fit-weapons` (the guns' `VrWeapon` rows, `src/assets/weapon_fit.cpp`) derive from the stock data what would otherwise be authored by hand, as a starting point; a temporary bootstrap, to be removed once the data stands on its own. They write ordinary asset files (`src/assets/bootstrap.cpp`), hand-owned like any other: a hand edit is just an edit.

- **Fill missing (default):** per asset the generator fills in our file of that name and kind wherever it lives (`bootstrap::file_for`), else a new one in its folder (`models/vehicles/`, `templates/vehicles/`, `templates/weapons/`: `kind`, `inherits` = the stock name, its keys). Into an existing file it only adds what's missing: a key the file lacks (tables merged key by key, so a node or field it has is left), and in a row array (`PhysicalLink`) its one row, matched by `NAME` (a file without the array gets the stock rows restated + the row). A value a file holds is never replaced, so a later run can't undo a hand edit. `kind` / `inherits` of an existing file are never touched.
- **`--force`:** re-derives: the values the generator owns (its keys, its row) are overwritten where they differ; other keys and rows stay.
- Without `--write` a run only reports. Each run lists per file `created` / `added <keys>` / `forced <keys>` and the totals (created, added to, forced, left).
- A model's file is named by its name where `docs/reverse_engineering/data/names.txt` knows it (`civ_veh_car_phoenix_racing.toml`), else its hash ([identifiers](#identifiers): one asset either way). A model override's file name is its block's name (`blocks\MC2VR\<model>_P00n_Qq.block`) and the ASET order is the file order, so naming a model changes the wad's PTHS / INDX order but no file in it.
- Content today: `models/vehicles/<model>.toml` per vehicle model with placements (`HP_VR_SteeringWheel` (a car or bike) and one `HP_VR_SeatHips_<seat hardpoint>` per first-person seat with a clip; 118 models); `templates/vehicles/<Name>.toml` per car template (`[[PhysicalLink]]`: the stock rows restated, then the wheel's, `child` = the nearest-radius wheel template, a bike's the nearest-radius handlebar template) and per seat template seated where there are hips (`[VrSeat] HasHips = 1`; 98); `templates/weapons/<Name>.toml` per stock template of `Equipment.Type` 0 (the carrier's slot guns; 73): a full `[VrWeapon]` row, `OneHanded = 1` where `Equipment.EquipmentClass` is the word `Pistol` (14: the pistols, machine pistols incl. Uzi, TMP, PP2000 and the Window Spawner one, the flare and laser designators), else 0, and `SupportStart` / `SupportEnd` the defined defaults (0.3 / 0.85). A Name shared by several stock templates gets nothing (none for the guns).

## Axes and units

- **Blender coordinates = engine model coordinates**, metres. The exporter writes glTF (x, y, z) = Blender (x, z, −y); `assets.axes_gltf_to_engine` maps back: engine = (x_gl, −z_gl, y_gl), a rotation, so winding and normals carry over.
- UVs: engine (u, v) = glTF (u, v) = Blender (u, 1 − v).
- Winding: glTF fronts are counter-clockwise (`cross(b−a, c−a)` out); the strips keep it ([Layout](#layout)). A mirroring node transform flips triangles and normals back.

## Layout (mirrors the stock wads)

- One block, `blocks\MC2VR\mc2vr_P000_Q3.block`, holding every new model and script; one ASET entry per model `{hash, FFFF, FFFF, FFFF, 0, 19}` (Q3 only, as Loading.wad's assets). Overridden models each add a block of their own ([Model overrides](#model-overrides)).
- Header page, the stock per-type salt table, INDX / ASET / PTHS (+ the stock marker) at 0x8000, blocks from 0x208000, the INDX words and the `sges` stream exactly as the stock ones ([wad_format.md](reverse_engineering/wad_format.md)). CSUM's count = the most files in one block; its value: ours is a CRC of INDX+ASET+PTHS (meaning unknown).
- Each Model as the stock one-node props without collision (vz.wad `c30001` `E55C541A`, resident2 `58B3F137`): INFO, HIER (one node named after the model, identity), MTRL, SEGM `{0, 0, 1}`, GEOM {INFO, INDX `[0]`, MESH {INFO, PRMG {INFO, STRM, AREA, IBUF, PRMT}}}. INFO as resident2's single-LOD-set props: flags `0x290`, one LOD set, 30.0 / 5.0, LOD masks `(0, 0, 1, 0)`. Each UCFX ends with its CSUM trailer.
- PRMG as the W8's PgDiffFP sub-meshes: stride 20 (position FLOAT16_4 w 1, texcoord FLOAT16_2, normal FLOAT16_4 w 1; no tangent: no normal map), vertex-shader keys `35957B11` / `A9EA4CF7`; one triangle strip with degenerate joins per material part concatenated directly in IBUF, AREA = a half-float area per consecutive IBUF triple (`ibuf.size() - 2`, 0 for degenerates), one PRMT range per material and `merged` reusing those ranges (depth-prepass-eligible ranges first so `MeshBatch_EmitDepthPrepass`'s `merged[0]` gate doesn't skip opaque parts alongside blended ones; `MeshBatch_EmitShadow` checks each merged range's `cast_shadow` bit); sphere and boxes from the full-precision positions.
- Strips (`rigid.stripify`): greedy walks across shared edges, strip triangle k = (s[k], s[k+1], s[k+2]) for even k, (s[k+1], s[k], s[k+2]) for odd k (the stock convention: an even triangle's `cross(b−a, c−a)` faces out); each strip starts on an even position. The build asserts the strip decodes to exactly the source triangles, wound the same.

## Steering wheels

- **Vehicle interior parts** live in `assets/models/vehicle_interior/` and `assets/templates/vehicle_interior/`, hand-made: today the wheels and the bikes' handlebars (the wheel models for now).
- Source `models/vehicle_interior/steering_wheel.blend` (first made from the former procedural wheel, at r 20 cm; edit it in Blender): one object, material `steering_wheel`.
- **Models** `mc2vr_steering_wheel_r15`, `_r18`, `_r19`, `_r22`, `_r25`, one rigid_model file each: rim radius (the tube's centre line) n cm, the one source at `scale` = n / 20 (tube, spokes and hub scale with it), since an attached object's pose has no scale. Each carries `HP_VR_Rim` (`[nodes.HP_VR_Rim]`, offset (0.20, 0, 0) in source units, scaled with the model): 3 o'clock on the rim's centre line as the driver sees it (+X = the driver's right): the templates' `VrSteeringWheel.RimHardpoint` (its default), whose distance from the origin in XY the carrier and fit-seats read as the radius. The sizes are the ones the fits use.
- **Wheel base template** `templates/vehicle_interior/MC2VR Steering Wheel.toml` (`8000F00D`): a template from scratch with `Name`, `ModelName` (`mc2vr_steering_wheel_r18`) and a `VrSteeringWheel` row (`RimHardpoint = "HP_VR_Rim"`, `LockAngle = 90.0`, `ControlType = 0`), what makes its descendants steering controls. Name + ModelName is all a static prop riding a parent's hardpoint carries: the stock PhysicalLink child `VZ Antenna` (`800085BD`) has ModelName + Name (+ `BoneCtrlTentacle`, its sway), "Action Hijack Prop (Pistol)" (`800075E3`, the base's former parent) ModelName + Name only; the world it writes is byte-identical to the derived one's (2026-12-27).
- **Size templates** `templates/vehicle_interior/MC2VR Steering Wheel r<n>.toml`: inherit the base, only their ModelName = `mc2vr_steering_wheel_r<n>`; ids `8000F001`, `F004`, `F005`, `F008`, `F00B` ([the id range](#template)). **Handlebar templates** `MC2VR Handlebars r<n>.toml`: inherit the base, the same models, `VrSteeringWheel.ControlType = 1`; ids `8000F003`, `F006`, `F007`, `F009`, `F00A`. [fit-seats](vehicle_first_person.md#generated-placements) chooses among the templates there are: every template of ours but the base whose resolved template has a `VrSteeringWheel` row, its ModelName one of our rigid_models carrying the row's `RimHardpoint` (else an error), the radius read from the built model (so `--glb-dir`, default `build/assets`); the nearest to the fitted radius among the handlebars for a Motorcycle-class seat (none: the wheels), among the wheels otherwise. A new size = a model file and a template file; fit-seats refuses to run without the base or without any control template.
- **Axes:** centre at the origin; the wheel plane is XY (flat in Blender); **+Z (Blender up) is the column axis, pointing toward the driver**; +Y is 12 o'clock. Spokes at 3, 6 and 9 o'clock; the hub is dished away from the driver.
- At r 20: rim tube r 1.6 cm (36 × 8 segments), flat spokes 2.8 × 1.0 cm, hub r 4.2 cm, z −4.0 … −1.0 cm, 16 sides with caps: 447 vertices, 660 triangles, 13 KB each.
- Name hashes: r15 `0355EFFC`, r18 `E54F04FD`, r19 `7B4C1F88`, r22 `48E2CC3E`, r25 `52F4251D`.
- **Editing:** open `steering_wheel.blend`, keep the axes and the origin at the rim's centre, the rim radius at 20 cm (the files' `scale` and `HP_VR_Rim` assume it), the material name (or update the asset files' `blender_material`), UVs inside the material's patch; save, `cmake --build build/win32`. Smooth / flat shading and split normals come through the export.

## Handheld PDA

- Source `assets/models/pda.blend` (edit in Blender): a 2-material rugged tablet (`21.2 × 12.8 × 1.6 cm`, centred at origin, +Z front, +Y up, +X right) with a recessed 16:9 screen opening (`19.2 × 10.8 cm`) on the front face ([menus.md](menus.md#handheld-pda)).
- Model `assets/models/mc2vr_pda.toml` (`8E032D29`, `kind = "rigid_model"`):
  - `mc2vr_pda_body` (`blender_material = "pda_body"`): `PgDiffFP`, `cast_shadow`, texture `global_veh_civilian_interior` (UVs in its uniform dark patch) — outer casing, front bezel, 1 mm recess walls, and opaque dark backing at `z = +0.007`.
  - `mc2vr_pda_screen` (`blender_material = "pda_screen"`): `PgDiffEmisFP`, `alpha_blend` + `premultiplied`, diffuse/specular/ambient 0 and emissive 1, textures `["mc2vr_pda", "mc2vr_pda"]` (engine-registered `1280×720+D24S8` layer target, [gui_layer_targets.md](gui_layer_targets.md)) — recessed front screen quad at `z = +0.0075`.
  - Hardpoint `[nodes.HP_VR_Grip]` (tunable in `mc2vr_editor` on `mc2vr_pda`): defines the grip point aligned onto the player's stock left palm bone (`FA761573`); `vr/pda_handheld` links `MC2VR PDA` to `FA761573` with `local = inverse(HP_VR_Grip)`.
  - Hardpoint `[nodes.HP_VR_Screen]` at `offset = [0.0, 0.0, 0.0075]` (screen centre, +X right, +Y up, +Z out of screen).
- Template `assets/templates/pda/MC2VR PDA.toml` (`8000F011`, from scratch, resolved at runtime via `Template_FindByNameHash("MC2VR PDA")`): `Name`, `[ModelName]` (`Model = "mc2vr_pda"`), `[[EquipmentDock]]` (`RemoteHardpoint = "FA761573"`, `LocalHardpoint = "HP_VR_Grip"`, `priority = 1.0`), and `[VrDisplay]` (`ScreenHardpoint = "HP_VR_Screen"`, `GripHardpoint = "HP_VR_Grip"`, `ScreenWidth = 0.192`, `ScreenHeight = 0.108`, `Interactive = 1`).
- Satellite Designator override `assets/templates/weapons/Satellite Designator.toml` (inherits stock `Satellite Designator`, `800052F3`): reuses `mc2vr_pda` (`[ModelName]`) + `[[EquipmentDock]]` (`FA761573` / `HP_VR_Grip`) + `[VrDisplay]` (`ScreenWidth = 0.288`, `ScreenHeight = 0.162`, `Interactive = 0`) + `[VrWeapon]` (`OneHanded = 1`, [satellite_designator.md](satellite_designator.md)).

## Support slot display

- Template `assets/templates/support_slot/MC2VR Slot Display.toml` (`8000F00E`): from scratch, `Name` + `ModelName`, spawned by the support slot on `HP_VR_Support` with its instance `g_Rel_ObjectModel` set from the selected designator template's stock `ModelName` ([support_slot.md](support_slot.md#assets--display-prop)).

## Material

The W8's stock material `CFC6F101` (stock model `9C318A56`, MTRL entry 3), written out in each wheel model file (`models/vehicle_interior/`); the bytes equal the stock ones (checked with `copy_stock`): PgDiffFP (`343AF931`), flags `cast_shadow` (0x80), surface None (`4FF9F863`), one texture `54255BDB` = `global_veh_civilian_interior` (vz.wad `c39999_P000_Q3`, 512² DXT1; resolved lazily by hash). The W8 draws its own steering wheel rim with it, at UV ≈ (0.87–0.95, 0.06–0.14): a uniform dark grey (~62/255). All our UVs stay inside that patch.

## OPEN

- **Model overrides, geometry edits:** drop the car's static steering wheel (not a SEGM entry or range of its own: triangles inside the body's interior range, so an IBUF edit, in the LOD0 body of the car's Q2 file, which split overrides copy unchanged: [reverse_engineering/model_hier.md](reverse_engineering/model_hier.md#rules-for-the-toolset)); add bones (same note); split a shared head/body material so the head ranges reference a material of their own ([head_hiding.md](head_hiding.md#assets)). Material fields and appended hardpoints are built ([model](#model)).
- **Inheritance, not built:** removing or adding model materials and removing nodes (index remapping: SEGM, SKIN palettes, PHY2); moving a stock node (a stock rest rotation has no exact Euler form in the stock layer; children and bones' inverse binds need a rule); deriving a new model from a stock one (`inherits` another name: the repack under a new name and its ASET/streaming are unchecked); fragments including fragments.
- **A template from scratch live:** the wheel base became one 2026-12-27 (its world byte-identical to the derived one's, so the size templates spawn as before); the wheel still spawning and attaching is unchecked in game.
- **Derived templates live:** one derived id (`8000F000`), a `PhysicalLink` row on a vehicle template and a split-model override (the Phoenix's) worked in game, 2026-12-27 ([vehicle_first_person.md](vehicle_first_person.md#wheel), engine test); a derived inventory template's saves and GUID lookups are still open ([tdb_format.md](reverse_engineering/tdb_format.md#open)).
- Several nodes, LODs on rigid models (multi-material rigid models are built: one PRMT range per material in a single PRMG).
- Live: whether a Q3-only model with empty Q0–Q2 slots streams, whether the CSUM value is checked anywhere.
- Flags `0x290` (props/cells) vs `0x90` (vehicles) for an attached model: no reader of the bits traced.
- The vertex-shader keys' names (copied, not derived).
