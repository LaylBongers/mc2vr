# Mod assets: `mc2vr.wad`

The mod's own wad: new models in the engine's own formats, laid out as the original pipeline exports them, built from source assets in `assets/` (no game data needed), plus opt-in patches of stock models ([Model patches](#model-patches)), our versions of stock scripts ([mod_scripts.md](mod_scripts.md)). Pipeline since 2026-12-24. Formats: [reverse_engineering/asset_pipeline.md](reverse_engineering/asset_pipeline.md), [reverse_engineering/wad_format.md](reverse_engineering/wad_format.md). First user: the visible steering wheel ([vehicle_first_person.md](vehicle_first_person.md#wheel)).

## Pipeline

- **Sources** (`assets/`, committed): one TOML file per asset, `assets/<category>/<name>.toml` (what a .blend can't hold), next to its sources (`*.blend` authored in Blender, `*.lua`), and `assets/package.toml` ([Asset files](#asset-files)).
- **Step A, export:** `blender -b --factory-startup <x.blend> --python tools/blender_export_gltf.py -- build/assets/<x>.glb`: Blender's built-in glTF exporter, standard +Y-up glTF; options this Blender doesn't know are skipped.
- **Step B, convert + pack:** `python3 -I tools/mc2vr_assets build [--game-data <GAME_DIR>/data]`: asset files + `.glb` → `build/assets/<model>.model` (one UCFX Model each) + `build/data/mc2vr.wad`. Pure Python (`tomllib`, own GLB reader), deterministic. Patched stock models (patch_model, patch_rig) and the patched `world` (patch_template) only with `--game-data`, else left out with a message.
- **CMake** (top-level `CMakeLists.txt`, win32 configure; target `mc2vr_wad`, in `ALL`): one custom command per .blend (DEPENDS the .blend and the export script), one for the wad (DEPENDS the asset files, the .glbs, `tools/mc2vr_assets/*.py`, `tools/tdb_dump.py`). The asset files are globbed (`assets/*.toml`, `assets/{models,rigs,templates,scripts}/*.toml`, `CONFIGURE_DEPENDS`: adding or removing one re-configures) and each is a configure dependency (they name the sources: `mc2vr_assets sources` / `script-sources`); the configure writes the list to `<build>/mc2vr_asset_files.txt` only when it changes, and the wad DEPENDS on it, so a removed asset repacks. Blender is required at configure (`find_program`; `-DBLENDER_EXECUTABLE=` to point at one). **Game data is opt-in:** cache variable `MC2VR_GAME_DATA` (`-DMC2VR_GAME_DATA=<GAME_DIR>/data`; default empty = patched stock models and `world` left out, configure says so); set, it passes `--game-data` and the wad DEPENDS on its `*.wad`. `launch.sh` passes it from `launch.conf` when it configures win32 (CMake doesn't read `launch.conf`: that's the launcher's config); an existing build dir needs it once: `cmake -B build/win32 -DMC2VR_GAME_DATA=<GAME_DIR>/data`.
- Generated files only under `build/` (`build/assets/`, `build/data/`), never in `assets/` or `data/`.
- **Deploy:** `launch.sh` builds the target only if the wad is missing, and copies it (`cp -u`) to **`<GAME_DIR>/mc2vr/data/mc2vr.wad`**, never into the game's `data\`. Mounting it is the carrier's job ([asset_pipeline.md](reverse_engineering/asset_pipeline.md#the-mod-package)). After editing assets, build (`cmake --build build/win32`) before launching.

## The tool: `tools/mc2vr_assets/`

- `formats.py`: UCFX chunk trees, the typed Model data model, blocks and the wad (writer, `WadReader`), the stock round trip. `WadReader.find_file` / `load_model` find a file by name or hex hash through ASET, as the engine does (Q3 block first).
- `gltf.py`: GLB reader (default scene, node transforms applied, POSITION / NORMAL / TEXCOORD_0 / indices / material names).
- `rigid.py`: triangle list → strips, the rigid Model ([Layout](#layout)), `check_geometry`.
- `assets.py`: the asset files (`Assets`: discovery, `package.toml`), materials, asset kinds (dispatch table `ASSET_KINDS`), `patch_model` (with the rig records of the model, `stock_model_patches`).
- `rigs.py`: patch_rig records appended to a Model's HIER ([patch_rig](#patch_rig)).
- `templates.py`: the template database `world` (COMP rows, `flgs`, the Name lookup) and patch_template ([patch_template](#patch_template)).
- `heads.py`: a character model's draw ranges classified head / seam / body from the skin weights ([Model patches](#model-patches)).
- Commands: `build`, `sources`, `script-sources`, `check-scripts` ([mod_scripts.md](mod_scripts.md)), `list` (names + hashes), `verify <wad>` (ours or stock), `roundtrip <wad> <block regex>`, `materials <wad> <model>` (a stock model's materials as `[materials.<name>]` tables for a rigid_model's file), `suggest-head <wad> <model>...` (the head-only and shared materials, and the content of `models/<model>.toml`, a `patch_model`). `--assets <dir>` (before the command) reads another asset directory; default the repo's `assets/`.

## Asset files

```
assets/
  package.toml                  package-wide settings
  models/<name>.toml            kind = "rigid_model", + its .blend source(s)
                                kind = "patch_model"
  rigs/<name>.toml              kind = "patch_rig" (the name names the patch only)
  templates/<Name>.toml         kind = "patch_template" (<Name>: the stock template's Name)
  scripts/<name>.toml           kind = "script", + its .lua source
```

- **One TOML file per asset; the file name (stem) is the asset's engine name** (a patch_rig's is only the patch's name; a patch_template's is the edited template's `Name`) (hashed by the tool): a model's name (a variant family's base name), a script's module name, the stock model a `patch_model` edits (the patched model overrides it, as a script of a stock module's name does). `kind` is inside the file and must be one its directory holds; the name is not repeated inside (a `name` / `id` field is refused). A name used by two files (in different categories) is an error.
- **Paths are relative to the asset file's directory** (`source = "steering_wheel.blend"` in `models/`): an asset and its sources move as a unit. Several assets may share a source (the gun panels' `gun_panel.blend`; `sources` lists each once). Sources of models need distinct file stems (each exports to `build/assets/<stem>.glb`).
- Discovery: `assets/{models,rigs,templates,scripts}/*.toml`, in that category order, each by file name: that is the wad's order (the package block's files: rigid models, then scripts; then one block per patched stock model, the patch_models' in file order then the rig-only ones by name; then the patched `world`'s block). Other files are ignored.
- The files carry no boilerplate comments; this section is the schema (a future editor's reference). Values are names, not hashes, except where a stock name is unknown: 8 hex digits are accepted for `copy_stock`, `from_model` and a patch_model's materials.
- **Editing:** add an asset = add a file in its category (CMake re-configures on its own); rename = rename the file (the engine name changes: the runtime finds our models by name hash, so keep the names it uses); remove = delete the file (and its sources if unshared). Then `cmake --build build/win32`.

### package.toml

- `block` (default `'blocks\MC2VR\mc2vr_P000_Q3.block'`): the path of the wad's one block for new models and scripts; patched models get `<dir>\<model>_P000_Q3.block` beside it ([Layout](#layout-mirrors-the-stock-wads)). No other fields.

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

### patch_model

```toml
kind = "patch_model"                 # models/pmc_hum_mattias.toml: the stock model of that name
wad = "vz.wad"                       # optional, the default

[materials]                          # edits of its stock materials, by name or hash
50853F01 = { add_flags = ["first_person_hidden"] }
```

- [Model patches](#model-patches). Only `kind`, `wad`, `materials`; each edit only `add_flags` (flag names as above).

### patch_rig

```toml
kind = "patch_rig"                   # rigs/player_gear.toml
models = ["pmc_hum_chris", ...]      # the stock models it edits (each a Q3-only model, as patch_model)
wad = "vz.wad"                       # optional, the default

[nodes.HP_BeltGrenade]               # the key is the record's engine name (hashed)
parent = "Bone_Hips"                 # a node of every listed model, by name or 8 hex digits
offset = [0.13, -0.02, 0.12]         # m, model axes, from the parent's rest origin
rotation = [0, 0, 0]                 # XYZ Euler degrees, model axes (optional)
```

- Each record is appended to every listed model's HIER ([reverse_engineering/model_hier.md](reverse_engineering/model_hier.md#rules-for-the-toolset), "Append a record"): flag 0, local = its model-space rest × the parent's inverse rest (so it follows the parent bone), inverse bind = the inverse of its rest, bbox ±0.01, last in the parent's child chain, INFO node count + 1. A hash the model already has is refused. Model axes for the player models: +X the character's left, +Y up, +Z forward.
- Merged with the model's patch_model (if any) into one patched model; a model only patch_rig assets edit gets its own block the same way. Validation (2026-12-26): only the new node, one sibling link, INFO and the CSUM differ from stock (plus the patch_model's material flags); the record's rest = the parent's rest + offset.

### patch_template

```toml
kind = "patch_template"              # templates/Grenade.toml: the stock template whose Name is "Grenade"

[[EquipmentDock]]                    # a row added for the template (repeatable, any existing component)
priority = 1.0                       # the component's field names (hashed); omitted fields 0
RemoteHardpoint = "HP_BeltGrenade"   # 32-bit fields: a number, a name (hashed) or 8 hex digits
```

- The build reads the stock `world` from `<game data>/vz.wad`, adds a row group `{1, template, row}` per row (COMP `info` row count + 1) and sets the component's bit in the template's `flgs` bitmask, and packs the whole file as `blocks\MC2VR\world_P000_Q3.block`, ASET `{50075B3B, FFFF, FFFF, FFFF, block, 17}`, overriding the stock one ([reverse_engineering/tdb_format.md](reverse_engineering/tdb_format.md#loading-static-2026-12-26)). Also written to `build/assets/world.tdb`.
- Only components that exist in the stock data (their readers are the game's), fixed-size rows, not link components (their rows carry a child template: OPEN). The Name must be unique among templates.
- Validation (2026-12-26): the stock `world` round-trips byte-identical; the patched one differs only in the edited COMP (`info`, `data`) and `flgs`.

## Model patches

`kind = "patch_model"` (since 2026-12-25): edits to the stock Model named by the key, read from `<game data>/<wad>` (`wad`, default `vz.wad`) through ASET as the engine finds it (`WadReader.find_file`), its materials edited, re-serialized under its stock name. Everything but the edited fields comes through byte-identical (the model must round-trip, checked).

- **Edits:** `[materials]` `<material> = { add_flags = [...] }` in `models/<model>.toml` (flag names; a field already set in the stock word is refused). Only material edits so far.
- **`first_person_hidden`** on the player models' head materials: authored per model (`models/<model>.toml`; materials by name where recovered ([reverse_engineering/asset_names.md](reverse_engineering/asset_names.md), e.g. `"DefaultLib.hair"`), else by hash; a comment lists the materials left out as shared), proposed by `suggest-head` (`heads.py`, which prints the file's content): every draw range classified by what it hangs on (rigid: a node under `Bone_Head` = head) or its vertices' bones (skin: any weight on the `Bone_Head` subtree = head vertex; only `Bone_Neck` / `Bone_Chest` / `Bone_{L,R}Shoulder` = seam, the neck's base at y 1.41–1.65 m; anything else = body); a range is head with a head vertex and no body vertex. The build refuses the flag on a material a non-head range also draws (it would cut the body). Coverage: [head_hiding.md](head_hiding.md#assets).
- **Layout:** each patched model in a block of its own, `blocks\MC2VR\<model>_P000_Q3.block`, one ASET entry `{hash, FFFF, FFFF, FFFF, block, 19}`: as the stock player models (vz.wad: each Model in one Q3-only block, class 19; 14 in their own `pmc_hum_*_P000_Q3` block, mattias and chris in cell blocks `c30690` / `c33209` with their textures), so one costume's override doesn't make the others resident. A stock model with Q0–Q2 blocks is refused (the override would have to mirror them).
- What stays stock: the textures (their own ASET entries, the stock block), the class-34 file of the same hash next to `pmc_hum_mattias` / `pmc_hum_chris` (type `1CF649BB`, unnamed; its own ASET key, hash ^ salt[34]).
- The stock bytes never enter git: `build/assets/<model>.model` and the wad only.
- Validation (2026-12-25): the 16 edited models differ from stock in exactly the listed flag words (140) and the CSUM; `verify` passes; same inputs → byte-identical wad; without game data the wad is byte-identical to the one before stock models. `0x1000` is unset in all 16,161 stock materials (vz.wad, shell.wad, Loading.wad).
- Live (2026-12-25): the engine loads the patched `pmc_hum_mattias` over the stock one, although its stock cell block `c30690` is loaded too ([head_hiding.md](head_hiding.md)).

## Axes and units

- **Blender coordinates = engine model coordinates**, metres. The exporter writes glTF (x, y, z) = Blender (x, z, −y); `assets.axes_gltf_to_engine` maps back: engine = (x_gl, −z_gl, y_gl), a rotation, so winding and normals carry over.
- UVs: engine (u, v) = glTF (u, v) = Blender (u, 1 − v).
- Winding: glTF fronts are counter-clockwise (`cross(b−a, c−a)` out); the strips keep it ([Layout](#layout)). A mirroring node transform flips triangles and normals back.

## Layout (mirrors the stock wads)

- One block, `blocks\MC2VR\mc2vr_P000_Q3.block`, holding every new model and script; one ASET entry per model `{hash, FFFF, FFFF, FFFF, 0, 19}` (Q3 only, as Loading.wad's assets). Patched models each add a block of their own ([Model patches](#model-patches)).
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

## OPEN

- **Model patches, geometry edits:** drop the car's static steering wheel (not a SEGM entry or range of its own: triangles inside the body's interior range, so an IBUF edit; and cars are Q3 + Q2 split models, which `patch_model` refuses today: [reverse_engineering/model_hier.md](reverse_engineering/model_hier.md#rules-for-the-toolset)); HIER edits (append records, add bones: same note); split a shared head/body material so the head ranges reference a material of their own ([head_hiding.md](head_hiding.md#assets)). Material edits are built ([Model patches](#model-patches)).
- Several engine materials per model (one PRMT range each; the merged list's rule unread), several nodes, LODs.
- Live: whether a Q3-only model with empty Q0–Q2 slots streams, whether the CSUM value is checked anywhere.
- Flags `0x290` (props/cells) vs `0x90` (vehicles) for an attached model: no reader of the bits traced.
- The vertex-shader keys' names (copied, not derived).
