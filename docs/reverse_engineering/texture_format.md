# Texture files

The engine's `texture` files (type hash `F011157A`, ASET class 27), from the data (2026-12-27): every one of vz.wad's 13,340 textures (and shell.wad's 482, Loading.wad's 4) reads with this layout and its BODY sizes add up exactly. The reader copying INFO into the `TextureView` is `FUN_00750c40` ([texture_filtering.md](texture_filtering.md)); its field-by-field mapping wasn't checked against the code, so the names below are from the data. Containers: [wad_format.md](wad_format.md); the library's reader: [../asset_library.md](../asset_library.md) (`texture`).

## Layout

- **The Q3 file** (the asset's Q3 block, else its best one): UCFX `{NAME, INFO, BODY}`. NAME = the texture's name, NUL-terminated (`pmc_hum_jennifer_head`; the fonts carry their source path); its hash is the asset's.
- **INFO**, 0x22 bytes:

| off | type | field |
|---|---|---|
| 0x00 | u16 ×3 | width, height, depth (1) |
| 0x06 | u16 | level count (stock chains stop at 4×4: 512² has 8) |
| 0x08 | u16 | sampler flags (`TextureView.samplerFlags`: 0, `0x20` the `_sm` maps, `0x6` / `0xe` clamp (decals, terrain), `0x10`, `0x47` the fonts) |
| 0x0a | u16 | 1 = 2D, 2 = cube (only `global_defaultcubemap`: its BODY holds 6 chains) |
| 0x0c | u16 | 1 world textures; 2 most UI images, some weapon icons and `tinygeometry` textures (meaning unread) |
| 0x0e | u32 | format: FourCC `DXT1` / `DXT5` (`DXT3` none), else a D3DFORMAT (21 = A8R8G8B8: `cloud_noise` only) |
| 0x12 | f32 | 0, −1, −2, −3, −12; the fonts +1 (an LOD bias by its values) |
| 0x16 | u32 | the size of every level (of every face) |
| 0x1a | u16 ×4 | per quality Q0..Q3: the levels that tier's file holds, bit n = level n; Q3 `0xFFFF` = all |

- **BODY**: the tier's levels, largest first, each level's size the format's (DXT1 8 / DXT5 16 bytes per 4×4 block, A8R8G8B8 4 per pixel, BGRA in memory). A cube's six chains follow each other (face order unverified).
- **Quality tiers:** a mipmapped texture (64×128 and up seen; `_lod` textures and UI images not) mostly keeps its small levels in Q3 and its large ones in the Q2..Q0 blocks' files, which are UCFX `{BODY}` alone (e.g. `player_irish_default_body`, 512² DXT1: Q3 levels 3–7, Q2 level 2, Q1 level 1, Q0 level 0; `…_body_nm` DXT5: Q3 4–7, Q2 3, Q1 1–2, Q0 0). The ASET entry names a block in each tier's slot (`FFFF` where the masks say nothing). 81 vz.wad textures lack their largest level(s): a tier's file isn't found through their ASET entry (the library keeps the levels it has).
- Census (vz.wad): 7,957 DXT1, 5,382 DXT5, 1 A8R8G8B8; world textures mipmapped, UI images single-level.

## OPEN

- INFO `+0x0c` and the bias at `+0x12`: what reads them.
- The cube's face order.
