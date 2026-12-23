# `.wad` containers

Static, 2026-12-23. Reader: `tools/wad_extract.py` (list / extract blocks). The template database inside: [tdb_format.md](tdb_format.md).

- **Files:** `data/vz.wad` (the world, 2.5 GB, 11,370 blocks), `shell.wad`, `Loading.wad`, `English.wad`; same format.
- **Header** "FFCS", u32 2, u32 7, then 12-byte entries `{tag, offset, count}` for INDX, DATA, CSUM, ASET, PTHS, then a 0x90-byte blob (unread; a key or signature). The 7 doesn't count the entries.
- **PTHS:** NUL-separated block paths (`blocks\VZ\<name>_P<nnn>_Q<n>.block`), in INDX order. Names are cell coordinates (`c#-c#…`), mission states (`vz_state_*`), globals, `wpn_*` (sound banks only), `resident` (the always-loaded set).
- **INDX:** 12 bytes per block: first 32 KB sector, a word whose low bits count the block's `segs` streams, flags (low 16 bits = sector count; bit 31 set; bits 16+ unread).
- **ASET** (16-byte entries, asset hash first) and **CSUM**: unread. The extractor doesn't need them.
- **Block data:** back-to-back `segs` streams, each padded to the next stream. The magic reads "sges" in file order; then u16 4, u16 segment count, u32 unpacked size, u32 packed size; then 8 bytes per segment `{u16 packed, u16 unpacked (0 = 0x10000), u32 offset from the stream start | 1 = deflated}`. Segments are raw deflate (zlib wbits −15).
- **Unpacked block:** u32 file count, then `{name hash, type hash, 0, size}` per file, then the files in order. Hashes are `Lti_LazyNameHash` (fold-case FNV-1a, [shader_containers.md](shader_containers.md)), so type names resolve against the exe's strings: `TDB`, `texture`, `Model`, `animation`, `script`, `SoundBank`, `WaveBank`, `path`, `LineRegion`, …
- Most file types are `UCFX` chunk trees ([tdb_format.md](tdb_format.md#ucfx)).

## OPEN

- The other file types (models, textures, scripts) and the localization in `English.wad`.
