# `.wad` containers

Static, 2026-12-23. Reader: `tools/wad_extract.py` (list / extract blocks). The template database inside: [tdb_format.md](tdb_format.md).

- **Files:** `data/vz.wad` (the world, 2.5 GB, 11,370 blocks), `shell.wad`, `Loading.wad`, `English.wad`; same format.
- **Header** "FFCS", u32 2, u32 7, then 12-byte entries `{tag, a, b}` for INDX, DATA, CSUM, ASET, PTHS (0x48 bytes: all the package open reads, `FUN_00875200`), then at 0x48 a 36-entry u32 per-type-class salt table (identical in every wad; DATA's count is its size). DATA's offset (0x208000 in every wad) is the header area's size: the engine reads that much, copies INDX and ASET out and frees the rest.
- **PTHS:** NUL-separated block paths (`blocks\VZ\<name>_P<nnn>_Q<n>.block`), in INDX order, then a 258-character `x…x` marker (= `data/vz.bin` in vz / shell; another in Loading). Unread by the engine. Names are cell coordinates (`c#-c#…`), mission states (`vz_state_*`), globals, `wpn_*` (sound banks only), `resident` (the always-loaded set).
- **INDX:** 12 bytes per block. w0: first 32 KB sector (low 18 bits). w1: unpacked size in 32 KB units, rounded up (low 24 bits), the P number (bits 24–27), the top nibble a runtime load state. w2: sector count (low 16), resident size in 4 KB pages (bits 16–30: ceil(size / 4 KB) per Model file, textures their pixel data, other types 0), bit 31 set.
- **ASET** (16 bytes): `{u32 name hash, u16 block for Q0, Q1, Q2, Q3 (FFFF none), u32 type class}`; the lookup key is hash ^ salt[class] (`FUN_00875420`); stored hashes are plain.
- **CSUM** `{a, b}`: b = the most files in one block (sizes the registration table, `FUN_00872e70`; Loading 3, shell 416); a: returned by package vtable `+0x44`, no caller found, not a CRC of any region tried.
- **Block data:** back-to-back `segs` streams (one per block in the blocks checked), padded with zeros to the sector. The magic reads "sges" in file order; then u16 4, u16 segment count, u32 unpacked size, u32 packed size (the 16-aligned end); then 8 bytes per segment `{u16 packed, u16 unpacked (0 = 0x10000), u32 offset from the stream start | 1 = deflated}`, each segment 64 KB unpacked and starting 16-aligned (the gaps hold stale bytes). Segments are raw deflate (zlib wbits −15).
- **Unpacked block:** u32 file count, then `{name hash, type hash, 0, size}` per file, then the files in order, unaligned. (In P001+ blocks the third word is the size of the lower tiers' file: a mip chain offset.) Hashes are `Lti_LazyNameHash` (fold-case FNV-1a, [shader_containers.md](shader_containers.md)), so type names resolve against the exe's strings: `TDB`, `texture`, `Model`, `animation`, `script`, `SoundBank`, `WaveBank`, `path`, `LineRegion`, …
- Most file types are `UCFX` chunk trees ([tdb_format.md](tdb_format.md#ucfx)).
- Writer: `src/assets/wad.cpp`, `ucfx.cpp` ([../asset_library.md](../asset_library.md)); `mc2vr_packager verify` checks the INDX words, ASET and every UCFX CSUM of a stock wad.

## OPEN

- The localization in `English.wad` (textures: [texture_format.md](texture_format.md); scripts: compiled Lua, [gui_scripts.md](gui_scripts.md); models: [asset_pipeline.md](asset_pipeline.md#model)).
- CSUM's first word.
