# Mod assets: `mc2vr.wad`

The mod's own wad: new models in the engine's own formats, laid out as the original pipeline exports them. Built by `tools/mc2vr_wad.py` (no game data needed), 2026-12-23. Formats: [reverse_engineering/asset_pipeline.md](reverse_engineering/asset_pipeline.md), [reverse_engineering/wad_format.md](reverse_engineering/wad_format.md). First user: the visible steering wheel ([vehicle_first_person.md](vehicle_first_person.md#wheel)).

## Build and deploy

- `python3 -I tools/mc2vr_wad.py build [-o …]` → `build/data/mc2vr.wad` (deterministic). The win32 configure's `mc2vr_wad` target runs it (top-level `CMakeLists.txt`); `launch.sh` remakes it if it's missing or older than the tool and deploys it with `cp -u` to **`<GAME_DIR>/mc2vr/data/mc2vr.wad`**, never into the game's `data\`. Mounting it is the carrier's job.
- `list`: the model names and their name hashes. `verify <wad>`: reads any wad back (ours or stock). `roundtrip <wad> <block regex>`: re-serializes stock Models through the writer.

## Layout (mirrors the stock wads)

- One block, `blocks\MC2VR\mc2vr_P000_Q3.block`, holding every model; one ASET entry per model `{hash, FFFF, FFFF, FFFF, 0, 19}` (Q3 only, as Loading.wad's assets).
- Header page, the stock per-type salt table, INDX / ASET / PTHS (+ the stock marker) at 0x8000, blocks from 0x208000, the INDX words and the `sges` stream exactly as the stock ones ([wad_format.md](reverse_engineering/wad_format.md)). CSUM's count = the most files in one block; its value: ours is a CRC of INDX+ASET+PTHS (meaning unknown).
- Each Model as the stock one-node props without collision (vz.wad `c30001` `E55C541A`, resident2 `58B3F137`): INFO, HIER (one node named after the model, identity), MTRL, SEGM `{0, 0, 1}`, GEOM {INFO, INDX `[0]`, MESH {INFO, PRMG {INFO, STRM, AREA, IBUF, PRMT}}}. INFO as resident2's single-LOD-set props: flags `0x290`, one LOD set, 30.0 / 5.0, LOD masks `(0, 0, 1, 0)`. Each UCFX ends with its CSUM trailer.
- PRMG as the W8's PgDiffFP sub-meshes: stride 20 (position FLOAT16_4 w 1, texcoord FLOAT16_2, normal FLOAT16_4 w 1; no tangent: no normal map), vertex-shader keys `35957B11` / `A9EA4CF7`; one triangle strip with degenerate joins (the stock winding: an even strip triangle's `cross(b−a, c−a)` faces out), AREA = a half-float area per strip triangle (0 for degenerates), one PRMT range and its merged copy; sphere and boxes from the full-precision positions.

## Steering wheel family

- `mc2vr_steering_wheel_r14` … `_r26`: rim radius (the tube's centre line) 0.14–0.26 m in 1 cm steps, since an attached object's pose has no scale. The runtime picks the nearest to the fitted rim radius.
- **Axes** (model space, metres): centre at the origin; the wheel plane is XY; **+Z is the column axis, pointing toward the driver**; +Y is 12 o'clock. Spokes at 3, 6 and 9 o'clock; the hub (r 4.2 cm, z −4.0 … −1.0 cm) is dished away from the driver.
- Rim tube r 1.6 cm (36 × 8 segments), flat spokes 2.8 × 1.0 cm, hub 16 sides with caps: 447 vertices, 660 triangles, 13 KB each.
- Name hashes: r14 `7D58EEA1`, r15 `0355EFFC`, r16 `DD537593`, r17 `FB516636`, r18 `E54F04FD`, r19 `7B4C1F88`, r20 `D0E81F84`, r21 `EAEA8709`, r22 `48E2CC3E`, r23 `6AE5405B`, r24 `68F20928`, r25 `52F4251D`, r26 `D0EC9CB2`.

## Material

The W8's stock material `CFC6F101` copied verbatim: PgDiffFP (`343AF931`), flags 0x80, surface None (`4FF9F863`), one texture `54255BDB` = `global_veh_civilian_interior` (vz.wad `c39999_P000_Q3`, 512² DXT1; resolved lazily by hash). The W8 draws its own steering wheel rim with it, at UV ≈ (0.87–0.95, 0.06–0.14): a uniform dark grey (~62/255). All our UVs stay inside that patch, so the wheel looks like the stock car's.

## Validation (static, 2026-12-23)

- Round trip: 4,242 of 4,243 Models in vz.wad's P000_Q3 and P001_Q2 blocks re-serialize byte-identical through the data model (W8, M151, the props, all of resident2). The exception, `402B00E9` in `c30458-c20674_P001_Q2`, is a GEOM-only Q2 file with 8 zero bytes instead of the CSUM trailer.
- Our wad reads back with `tools/wad_extract.py`, `tdb_dump.block_files` / `ucfx_chunks` and the research scripts; `verify` passes on it and on the stock shell.wad / Loading.wad (CSUMs, INDX size and page words, ASET → block).
- Geometry: indices span exactly the vertices, every non-degenerate triangle faces along its normals, all rim normals point away from the tube's centre line, bbox ±(R + 1.6 cm) × z −4.0 … +1.6 cm.

## OPEN

- Live: mounting from `<GAME_DIR>/mc2vr/data/`, then the spawn + attach (`vr/steering_wheel_object`, [vehicle_first_person.md](vehicle_first_person.md#wheel)); whether the models draw lit and textured, whether a Q3-only model with empty Q0–Q2 slots streams, whether the CSUM value is checked anywhere.
- Flags `0x290` (props/cells) vs `0x90` (vehicles) for an attached model: no reader of the bits traced.
- The vertex-shader keys' names (copied, not derived).
