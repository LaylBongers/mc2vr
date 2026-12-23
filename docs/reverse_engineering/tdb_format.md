# Template database (TDB)

Static, 2026-12-23. Reader: `tools/tdb_dump.py <wad> <exe> list | dump <Component> [regex] | save <Component> <json>`. Container: [wad_format.md](wad_format.md).

- **Where:** one file of type `TDB`, named `world`, in `vz.wad`'s `resident_P000_Q3.block` (1.8 MB). A sweep of all `vz.wad` blocks for the scatter field hashes found only this file. Whether mission or level blocks carry override TDBs: OPEN.
- It holds every object template's component data, 195 components (`Ai` … `WeaponScatter` … `_HumanPhysics`), the same component names as `data/cdbsizes.ini`.

## UCFX

- Header: "UCFX", u32 data base, 0, 0, u32 entry count. Then 20-byte entries `{tag, offset from the base, size, siblings left, child count}`; an entry with children (`COMP`) has offset −1 and size 0, and its children follow it ("child count" counts all descendants; "siblings left" counts down to 0 within each parent). Leaf data back to back in entry order, unaligned. The file ends with `"CSUM", u32 crc`: CRC-32 (reflected, init 0, no final xor) of everything before the tag (every Model and Texture checked; the engine never compares the tag).
- TDB top level: `CHDR` (8 bytes), `enum` (enum types: name, hash, value count, then {name, hash, value} per value), `UNIQ` (a template id list), one `COMP` per component, `flgt` / `flgs` (unread).

## A component (`COMP`)

- `info`: name (NUL-terminated), name hash, an unread u32, row count, 0.
- `schm`: u32 field count, u32 row size, then `{type, field name hash, 0, offset}` per field. Types: 1/2 8-bit, 3/4 16-bit, 5/6/9 32-bit int, 7 float, 8 inline NUL-terminated string, 10 vec3 (3 floats).
- The engine reads the same table at load: each component's `*_RegisterFields` asks a lookup (e.g. `FUN_00656290`, EDX = field name, default on the stack) for {type, hash, offset} by hash, then reads the value there. The defaults in the code only apply when the data lacks the field.
- `data`: deduplicated rows. Groups of {u32 n, n template ids (`0x8000xxxx`), one row with its fields in offset order}.
- **Template names:** the `Name` component (field `NAME`, a string) maps template ids to display names (e.g. "Assault Rifle", "Mounted Heavy MG (Jeep) (VZ)").

## OPEN

- `UNIQ`, `flgt` / `flgs`, the `info` u32, `CHDR`.
- Template inheritance: whether a template without a row for a component falls back to a parent's row.
