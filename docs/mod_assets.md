# Mod assets: `mc2vr.wad`

The mod's own wad: new models in the engine's own formats, laid out as the original pipeline exports them, built from source assets in `assets/` (no game data needed). Pipeline since 2026-12-24. Formats: [reverse_engineering/asset_pipeline.md](reverse_engineering/asset_pipeline.md), [reverse_engineering/wad_format.md](reverse_engineering/wad_format.md). First user: the visible steering wheel ([vehicle_first_person.md](vehicle_first_person.md#wheel)).

## Pipeline

- **Sources** (`assets/`, committed): `*.blend` (authored in Blender) and `manifest.toml` (what a .blend can't hold).
- **Step A, export:** `blender -b --factory-startup <x.blend> --python tools/blender_export_gltf.py -- build/assets/<x>.glb`: Blender's built-in glTF exporter, standard +Y-up glTF; options this Blender doesn't know are skipped.
- **Step B, convert + pack:** `python3 -I tools/mc2vr_assets build`: manifest + `.glb` → `build/assets/<model>.model` (one UCFX Model each) + `build/data/mc2vr.wad`. Pure Python (`tomllib`, own GLB reader), deterministic.
- **CMake** (top-level `CMakeLists.txt`, win32 configure; target `mc2vr_wad`, in `ALL`): one custom command per .blend (DEPENDS the .blend and the export script), one for the wad (DEPENDS the manifest, the .glbs, `tools/mc2vr_assets/*.py`, `tools/tdb_dump.py`). The manifest is a configure dependency (it lists the sources: `mc2vr_assets sources`). Blender is required at configure (`find_program`; `-DBLENDER_EXECUTABLE=` to point at one).
- Generated files only under `build/` (`build/assets/`, `build/data/`), never in `assets/` or `data/`.
- **Deploy:** `launch.sh` builds the target only if the wad is missing, and copies it (`cp -u`) to **`<GAME_DIR>/mc2vr/data/mc2vr.wad`**, never into the game's `data\`. Mounting it is the carrier's job ([asset_pipeline.md](reverse_engineering/asset_pipeline.md#the-mod-package)). After editing assets, build (`cmake --build build/win32`) before launching.

## The tool: `tools/mc2vr_assets/`

- `formats.py`: UCFX chunk trees, the typed Model data model, blocks and the wad (writer, `WadReader`), the stock round trip. `WadReader.find_file` / `load_model` find a file by name or hex hash through ASET, as the engine does (Q3 block first).
- `gltf.py`: GLB reader (default scene, node transforms applied, POSITION / NORMAL / TEXCOORD_0 / indices / material names).
- `rigid.py`: triangle list → strips, the rigid Model ([Layout](#layout)), `check_geometry`.
- `manifest.py`: the manifest, materials, asset kinds (dispatch table `ASSET_KINDS`).
- Commands: `build`, `sources`, `list` (names + hashes), `verify <wad>` (ours or stock), `roundtrip <wad> <block regex>`, `materials <wad> <model>` (a stock model's materials as manifest entries).

## Manifest

```toml
[materials.mc2vr_steering_wheel]     # the key is the material's engine name (hashed)
shader = "PgDiffFP"
surface = "None"
flags = ["cast_shadow"]
textures = ["global_veh_civilian_interior"]
# or: copy_stock = "CFC6F101", from_model = "9C318A56", wad = "vz.wad"  (build --game-data <GAME_DIR>/data); renamed to the key

[assets.mc2vr_steering_wheel]        # the key is the model's engine name (hashed)
kind = "rigid_model"                 # dispatch key: "rigid_model", "script" (docs/mod_scripts.md); planned: "stock_patch"
source = "steering_wheel.blend"      # → build/assets/steering_wheel.glb
materials = { steering_wheel = "mc2vr_steering_wheel" }   # Blender material → [materials.*]
variants = { range = [14, 26], reference = 20 }  # <key>_r14..r26 (suffix default "_r{n}"), uniform scale n / 20
```

- Keys are engine names (no separate ids, no raw hashes): a material's key names it in the wad, an asset's key is its model name, with the variant suffix appended. Each model carries its own copy of its material (MTRL), so a copy of a stock material needs no stock name; only the texture and shader are stock resources, by name. Hashes (8 hex digits) are still accepted where a stock name is unknown (`copy_stock`, `from_model`).
- `flags`: a list of names (`formats.py` `MATERIAL_FLAGS`; meanings: [Material flags](reverse_engineering/asset_pipeline.md#material-flags)), e.g. `["alpha_test", "two_sided", "cast_shadow"]`; `[]` = opaque, no shadow. Integers only for bits no name covers (one entry, e.g. `0x1000`); the list must be what `materials` prints (one name per field, no integer for a named value), else the build names the canonical form.
- `rigid_model`: all mesh objects of the .blend's scene joined into one model per variant; without `variants`, one model `name` at `scale` (default 1).
- Each Blender material must be mapped; one engine material per model for now (OPEN).

## Axes and units

- **Blender coordinates = engine model coordinates**, metres. The exporter writes glTF (x, y, z) = Blender (x, z, −y); `manifest.axes_gltf_to_engine` maps back: engine = (x_gl, −z_gl, y_gl), a rotation, so winding and normals carry over.
- UVs: engine (u, v) = glTF (u, v) = Blender (u, 1 − v).
- Winding: glTF fronts are counter-clockwise (`cross(b−a, c−a)` out); the strips keep it ([Layout](#layout)). A mirroring node transform flips triangles and normals back.

## Layout (mirrors the stock wads)

- One block, `blocks\MC2VR\mc2vr_P000_Q3.block`, holding every model; one ASET entry per model `{hash, FFFF, FFFF, FFFF, 0, 19}` (Q3 only, as Loading.wad's assets).
- Header page, the stock per-type salt table, INDX / ASET / PTHS (+ the stock marker) at 0x8000, blocks from 0x208000, the INDX words and the `sges` stream exactly as the stock ones ([wad_format.md](reverse_engineering/wad_format.md)). CSUM's count = the most files in one block; its value: ours is a CRC of INDX+ASET+PTHS (meaning unknown).
- Each Model as the stock one-node props without collision (vz.wad `c30001` `E55C541A`, resident2 `58B3F137`): INFO, HIER (one node named after the model, identity), MTRL, SEGM `{0, 0, 1}`, GEOM {INFO, INDX `[0]`, MESH {INFO, PRMG {INFO, STRM, AREA, IBUF, PRMT}}}. INFO as resident2's single-LOD-set props: flags `0x290`, one LOD set, 30.0 / 5.0, LOD masks `(0, 0, 1, 0)`. Each UCFX ends with its CSUM trailer.
- PRMG as the W8's PgDiffFP sub-meshes: stride 20 (position FLOAT16_4 w 1, texcoord FLOAT16_2, normal FLOAT16_4 w 1; no tangent: no normal map), vertex-shader keys `35957B11` / `A9EA4CF7`; one triangle strip with degenerate joins, AREA = a half-float area per strip triangle (0 for degenerates), one PRMT range and its merged copy; sphere and boxes from the full-precision positions.
- Strips (`rigid.stripify`): greedy walks across shared edges, strip triangle k = (s[k], s[k+1], s[k+2]) for even k, (s[k+1], s[k], s[k+2]) for odd k (the stock convention: an even triangle's `cross(b−a, c−a)` faces out); each strip starts on an even position. The build asserts the strip decodes to exactly the source triangles, wound the same.

## Steering wheel family

- Source `assets/steering_wheel.blend` (first made from the former procedural wheel, at r 20 cm; edit it in Blender): one object, material `steering_wheel`.
- `mc2vr_steering_wheel_r14` … `_r26`: rim radius (the tube's centre line) 0.14–0.26 m in 1 cm steps, the one wheel scaled uniformly (tube, spokes and hub scale with it), since an attached object's pose has no scale. The runtime picks the nearest to the fitted rim radius **by name hash: keep the names**.
- **Axes:** centre at the origin; the wheel plane is XY (flat in Blender); **+Z (Blender up) is the column axis, pointing toward the driver**; +Y is 12 o'clock. Spokes at 3, 6 and 9 o'clock; the hub is dished away from the driver.
- At r 20: rim tube r 1.6 cm (36 × 8 segments), flat spokes 2.8 × 1.0 cm, hub r 4.2 cm, z −4.0 … −1.0 cm, 16 sides with caps: 447 vertices, 660 triangles, 13 KB each.
- Name hashes: r14 `7D58EEA1`, r15 `0355EFFC`, r16 `DD537593`, r17 `FB516636`, r18 `E54F04FD`, r19 `7B4C1F88`, r20 `D0E81F84`, r21 `EAEA8709`, r22 `48E2CC3E`, r23 `6AE5405B`, r24 `68F20928`, r25 `52F4251D`, r26 `D0EC9CB2`.
- **Editing:** open `assets/steering_wheel.blend`, keep the axes and the origin at the rim's centre, the rim radius at 20 cm (the variants' reference), the material name (or update the manifest's map), UVs inside the material's patch; save, `cmake --build build/win32`. Smooth / flat shading and split normals come through the export.

## Gun panels

- `mc2vr_gun_panel_left` `16786D77` / `mc2vr_gun_panel_right` `45BAF8F6` ([gun_panels.md](gun_panels.md); the runtime names them by hash: keep the names): one source, `assets/gun_panel.blend` (generated by `tools/blender_make_gun_panel.py`; one material `gun_panel`), mapped to a material per model. An 8 × 4 cm quad in XY, centred, front +Z, UVs upright from the front; 4 vertices, 2 triangles.
- Materials `mc2vr_gun_panel_left` / `_right`: PgDiffEmisFP, `alpha_blend` + `premultiplied`, colours diffuse / specular / ambient 0 and emissive 1, textures = the layer's render target twice (`mc2vr_gun_left` `AE06C0F2` / `mc2vr_gun_right` `27BFC069`, registered at runtime by `vr/gui_layer_targets`).
- Several assets may share a .blend (`sources` lists each once).

## Material

The W8's stock material `CFC6F101` (stock model `9C318A56`, MTRL entry 3), written out in the manifest; the bytes equal the stock ones (checked with `copy_stock`): PgDiffFP (`343AF931`), flags `cast_shadow` (0x80), surface None (`4FF9F863`), one texture `54255BDB` = `global_veh_civilian_interior` (vz.wad `c39999_P000_Q3`, 512² DXT1; resolved lazily by hash). The W8 draws its own steering wheel rim with it, at UV ≈ (0.87–0.95, 0.06–0.14): a uniform dark grey (~62/255). All our UVs stay inside that patch.

## Validation (static, 2026-12-24)

- Round trip: 4,242 of 4,243 Models in vz.wad's P000_Q3 and P001_Q2 blocks re-serialize byte-identical (`roundtrip vz.wad 'P000_Q3|P001_Q2'`). The exception, `402B00E9` in `c30458-c20674_P001_Q2`, is a GEOM-only Q2 file with 8 zero bytes instead of the CSUM trailer.
- `verify` passes on our wad and on the stock shell.wad / Loading.wad (CSUMs, INDX size and page words, ASET → block); `tools/wad_extract.py` and `tdb_dump.block_files` read ours.
- Against the former procedural wheels (`tools/mc2vr_wad.py`, removed): same 447 vertices / 660 triangles per model, indices 0..446, every triangle front-facing along its normals, all 333 rim normals away from the tube's centre line, UVs inside the patch. At r 20 the positions are identical; normals differ by ≤ 0.021 (Blender's averaged vertex normals vs the analytic ones). The other radii differ by design (uniform scaling: r 14 bbox ±0.151 × z −0.028 … +0.011, r 26 ±0.281 × −0.052 … +0.021). Strips: 802 indices (was 775).
- Build: a fresh configure + `mc2vr_wad` exports and packs; a second build does nothing; touching the .blend re-exports and repacks; touching the manifest re-configures and repacks; touching the tool repacks. Same inputs → byte-identical wad.

## OPEN

- **Stock-asset patching** (planned `kind = "stock_patch"`): read a stock model from vz.wad by name (`WadReader.load_model`), modify it (e.g. drop the car's static steering wheel: its SEGM/mesh entries), repack it under its stock name; our package is searched first, so it overrides. Needs `--game-data` at build time (the stock bytes can't be committed), so the default build must stay game-data-free (a separate output or an opt-in).
- Several engine materials per model (one PRMT range each; the merged list's rule unread), several nodes, LODs.
- Live: whether a Q3-only model with empty Q0–Q2 slots streams, whether the CSUM value is checked anywhere.
- Flags `0x290` (props/cells) vs `0x90` (vehicles) for an attached model: no reader of the bits traced.
- The vertex-shader keys' names (copied, not derived).
