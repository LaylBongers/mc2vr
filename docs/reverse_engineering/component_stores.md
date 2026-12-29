# Component stores

The C++ side of the template database: the store objects that hold component rows, how they register, how the TDB readers fill them and how a lookup resolves. Static, 2026-12-27. File format and load order: [tdb_format.md](tdb_format.md). Plates: `ComponentStore_Register`, `ComponentStore_Find`, `ComponentTable_FindSlot`, `ComponentTable_FindWithParent`, `ComponentTable_Set`, `ComponentRegistry_FindByNameHash`, `ComponentSystem_Init`, `TdbRegistry_RegisterReaders`, `TdbRegistry_RegisterEnums`, `ComponentStore_ApplyPresize`, `TdbField_ReadInt` / `TdbField_ReadFloat`; the layout is on the `g_Store_WeaponTrigger` plate (`0x017bb9f8`).

## The store object

- One 0x50-byte C++ static per component (228 of them, `0x017baf58` … `0x017bf788`), built by a CRT dynamic initializer (e.g. `FUN_0063f880` for `WeaponTrigger`) that fills the fields and calls `ComponentStore_Register`.
- Layout:

| off | field |
|---|---|
| `+0` | vtable, 20 slots |
| `+4` | i16 flag bit: the type's bit in the `flgs` masks; −1 until the `flgt` reader assigns it |
| `+6` | i16 registry id |
| `+8` | flags: bit 0 several records per parent (relations), bit 3 runtime-only (no template fallback, other list), `0x10` / `0x20` / `0x40` runtime flag-bit classes |
| `+0x10` | name hash (`ComponentStores_HashNames`, at each TDB load) |
| `+0x18` | the row table, a hash table with vtable `0x00bc5fe8` (shared by all stores) |
| `+0x1c` / `+0x20` | row count / slot capacity (0 until the first insert) |
| `+0x24` | i16 row size |
| `+0x26` / `+0x28` | page shift / rows per page (8 / 0x100 for `WeaponTrigger`) |
| `+0x2c` | hash multiplier `0x9e3779b9` |
| `+0x34` / `+0x38` | key array (handle per slot, −1 empty) / page array |
| `+0x3c` | name (`char*`) |
| `+0x48` | generation: +1 per new row (the weapon code caches lookups on it, `src/game/weapons.hpp`) |

- **The vtable is generic:** all 228 store vtables hold the same functions except `+0x30` (`GetRowSize`, a `mov eax, n; ret`, shared by stores of equal row size) and `+0x34` (`GetName`, returns the name string). The rest (find `+0x14` = `ComponentStore_FindOwn`, capacity `+0x24`, reserve `+0x38`, page size `+0x40`, count `+0x3c`, the stream copy slots, `+0x48`) only use the header fields and the row size. Relations (0x80-byte objects at `0x00df5b88` …) have vtables of their own.
- **Rows** live in the slot of their key: `pages[slot >> shift] + (slot & (perPage − 1)) * rowSize`. A slot is `(handle * 0x9e3779b9) % capacity`, linear probe (`ComponentTable_FindSlot`). `ComponentTable_Set(handle, row)` finds or inserts and copies `rowSize` bytes; it grows the table at 80 % load (through a thunk into `.securom`, `0x029b4000`).

## Registration

- **`ComponentStore_Register`** (`0x0064a6e0`, EAX = object): flag bit 3 clear (every component store and the template relations) → appended to `g_ComponentStoreList` (`0x00edaec8`, 512 slots, count `0x01175058`, 303 stock entries); bit 3 set (27 runtime relations such as `RuntimePhysicalLink` `0x00df8110`) → VM slot `0x024D3150` → plain `.text` `0x00538F22` appends to `g_RuntimeRelationList` (`0x00edaac8`, 256 slots).
- The lists are only walked: `ComponentStores_HashNames` and the id/sort pass at each TDB load, `ComponentRegistry_FindByNameHash` (the `flgt` reader), presize, `FUN_00672d90` (every store's `+0x3c` / `+0x20` at the start of `Tdb_LoadUcfx`), `FUN_00672e40` (every store's `+0x48`, a system descriptor slot), `FUN_00674810` (a large walk over both lists from `FUN_004f2c80`, unread).
- **Presize:** `GameShell_Run` → config load `FUN_004c2140` → `ComponentStores_ApplyPresizeSection`: for each registered store, its `GetName` is looked up in the config's `[presize]` section (the defaults are the exe's built-in config text, the same lines as `data/cdbsizes.ini`): `n1` above the capacity → reserve, `n2` → rows per page. A store registered after that keeps its constructor sizes and grows on demand.

## Readers

- **`ComponentSystem_Init`** (`0x0064a9e0`), once, through `FUN_00672d70` (system descriptor `0x00bcd258`, called from `GameState3_Update`): allocates three maps `{u32 capacity 0x200, u32 count, values*, keys*}` (key = component name hash, 0 empty, linear probe): `g_TdbLayoutReaderMap` `0x017bfb58`, `g_TdbFieldReaderMap` `0x017bfb6c`, `g_TdbLayoutVersionMap` `0x017bfb80`; then `TdbRegistry_RegisterEnums` (the code's enum types) and `TdbRegistry_RegisterReaders` (inline inserts, per stock component all three: a layout reader, its layout version, a field reader).
- **At a `COMP`'s `info`** (`Tdb_LoadUcfx` `0x00654af6`): expected = `g_TdbLayoutVersionMap[hash]` (absent: 0). Version equal (or CHDR bit 2, `0x01175053`) → `g_TdbLayoutReaderMap`, else `g_TdbFieldReaderMap`; no reader → the `COMP` is skipped. **Only the mismatch path sets `g_TdbStream`** (`0x00654ba9`, the COMP's stream, also the reader's argument), and it is never cleared. Both kinds share the ABI (called per id at `0x00654d46` / `0x00654dba`): a layout reader copies the row's raw bytes from the stream argument at the struct layout the code was built with (`FUN_00638a70`: one 0x30-byte read; `0x00638630`), a field reader (`*_RegisterFields`, e.g. `FUN_00657eb0`) builds the record through `TdbField_Read*` (field name hash → schm offset), so it reads any layout version (WeaponThrown: layout reader + version, `WeaponThrown_RegisterFields` in the field map, `0x00650784`). A `TdbField_Read*` reader called on the version-equal path reads a stale or null `g_TdbStream` (live 2026-12-27: null, an access violation at `0x006561c8`).
- **Reader ABI:** `cdecl int reader(u32 handle, Stream *s, u32 linkChild)`, `linkChild` read per row when `info` flag bit 0 is set, else 0. Called once per id of a row group; the loader rewinds the stream to the row (`g_TdbRowStart` `0x00edb6c8`, stream vtable `+0x1c` seek, `+0x20` tell) before each call.
- **What a reader does** (`WeaponThrown_RegisterFields`): fills a local row with `TdbField_ReadInt` / `TdbField_ReadFloat` / `FUN_00656800` (bits) / `TdbField_ReadEnum` (EDX = field name string, default on the stack; each hashes the name, finds it in the current schema `g_TdbSchemaFields` `0x00edb6dc` (count `0x00edb6e0`, 16-byte `{type, hash, ?, u16 offset at +0xc}`), seeks to row start + offset and converts by type), seeks to `g_TdbRowStart + g_TdbRowSize` (`0x00edaabc`), calls `ComponentTable_Set(handle, row)` on its store (EDI = store + 0x18), and when the row count changed bumps the generation and, if `0x00cfa58a` is set, `FlagStore_SetBit(handle, store+4)`.
- **`flgt`** (`0x00654e9e`): per listed type hash, `ComponentRegistry_FindByNameHash`; found with flag bit −1 → bit = `g_ComponentFlagBitCounter` (`0x01175104`) and the counter advances; not found → the counter advances (the bit stays reserved). `flgs` masks (32 bytes, 256 bits) are stored as read, so the file's `flgt` order is the runtime bit order. After the load `ComponentRegistry_AssignRuntimeFlagBits` gives the runtime relations with flags `0x10` / `0x20` / `0x40` (8 of them) the next bits. Stock: 215 + 8 of 256 bits used.
- `ComponentStore_Find` doesn't consult the flag bits: a store's rows are found whether or not its type is in `flgt`.

## Lookup

- `ComponentStore_Find(store, handle)` (ECX, EAX): flag bit 3 set → the handle's own row. Clear (all component stores) → `ComponentTable_FindWithParent`: own row, else `Handle_GetParent` (positive handles: instance record `+0x14` = its template; mutated code, `0x00665420` → `0x004e8236`) and the parent's row. Spawned objects (`World_SpawnObject`, `Object_InstantiateTemplate` link children, the player's guns) are instances of their template, so a template row answers for each of them; templates (negative ids) have no parent ([tdb_format.md](tdb_format.md#loading-static-2026-12-26)).

## What a new component type takes

- A store object with this layout, a copy of a stock store vtable with its own `+0x30` / `+0x34`, `ComponentStore_Register`ed before the TDB loads; reader / version entries in the maps after `ComponentSystem_Init` (the maps don't exist before it); a `COMP` in the `world` TDB (`info` version = the registered one), `flgt` entries for the flag bits, `flgs` bits on the templates.
- **Timing:** the carrier attaches before the process's main thread runs ([../launcher.md](../launcher.md)), so before the CRT initializers, `GameShell_Run`, `ComponentSystem_Init` and the `world` request (`Frontend_ReloadPackages`, later still).
- **Without the carrier** the same `world` loads: an unknown `COMP` is skipped and an unknown `flgt` type reserves its bit.

## Our components

Since 2026-12-27 (`src/carrier/hooks/vr_components.cpp`, declarations `src/game/components.hpp`, the row structs `src/carrier/hooks/vr_components.hpp`; the asset side, definitions in `assets/components/`: [../mod_assets.md](../mod_assets.md#vr-components)). As the engine's own: the data's `schm` describes the rows, the carrier's readers carry their field names and defaults in code (nothing shared with the toolchain). Static facts it rests on (2026-12-27):

- **The store's initializer** (`FUN_0063f880`, WeaponTrigger): vtable; `+4` / `+6` −1; `+8` 0; `+0xc` 0x100; `+0x14` 3; `+0x18` the row-table vtable `0x00bc5fe8`; `+0x24` row size; `+0x26` 8; `+0x28` 0x100; `+0x2c` `0x9e3779b9`; `+0x40` 0x100; the rest 0; `ComponentStore_Register` (EAX), then `+0x3c` = the name. Every store initializer seen follows it with only the vtable, row size and name changing. GetRowSize / GetName are `mov eax, imm32; ret` (ECX unused).
- **`ComponentTable_Set`** (EDI = store + 0x18, stdcall(handle, row), `ret 8`): table-relative `+4` count, `+8` capacity, `+0xc` row size, `+0xe` page shift, `+0x10` rows per page, `+0x18` (store `+0x30`) +1 per new handle, `+0x28` (store `+0x40`) the capacity of the first allocation (`FUN_0064a140`, EAX = table, when count = 0.8 × capacity, so at once on an empty table). `ComponentTable_FindSlot` returns −1 on a zero capacity. So a store built like the stock ones allocates on its first row.
- **The map insert** `FUN_00593c10` (ESI = map, stdcall(key, &value), `ret 8`; no duplicate check): the helper `TdbRegistry_RegisterReaders` ends with. The reader ABI's field reads: `TdbField_ReadInt` (`0x00656180`: EDX = name, default on the stack, caller pops, EAX; types 1–6, 9; 7 truncated), `TdbField_ReadFloat` (`0x00656290`: the same, XMM0). The schm offset is read as a u16. The stream seek: `g_TdbStream` (`0x00edb6d8`), vtable `+0x1c`, thiscall(pos lo, pos hi, origin 1).
- **`ComponentSystem_Init`** takes no inputs and tail-jumps to `TdbRegistry_RegisterReaders` (plain `ret`). `TdbResource_Load` calls `ComponentRegistry_AssignRuntimeFlagBits` at `0x00464745`, right after `Tdb_LoadUcfx`.
- **`ComponentStore_Register`'s `+6`:** component branch = the component count after the append + the runtime-relation count (so a store registered after every CRT initializer gets the largest id, 331 for the first of ours); runtime branch = the component count + its index. The `+6` readers are unread (`FUN_00674810`?).

The carrier, per row type of `hooks/vr_components.hpp` (its reader table in `vr_components.cpp`: name, row size, fields {name, int or float, default, row offset}):

- **Registration** (an InlineHook on `ComponentSystem_Init`, after the original returns, before any TDB loads): a 0x50-byte static store built as the initializer above, its vtable a copy of WeaponTrigger's (`0x00bbe688`) with `+0x30` / `+0x34` pointing at generated `mov eax, imm32; ret` stubs (row size, name), `ComponentStore_Register`, `+0x3c` / `+0x10` set; the reader inserted with `FUN_00593c10` into `g_TdbFieldReaderMap` only, no layout reader or version (the absent one reads 0, our `info` version is nonzero, so the loader always takes the by-name path; with CHDR bit 2 our `COMP` would be skipped, not misread). Until 2026-12-27 it went into `g_TdbLayoutReaderMap` with a matching version, and the field reads met a null `g_TdbStream` (fatal if the name hash is in any of the three maps, a store of that name exists or the list is full).
- **The reader** (one instantiation per type): `g_TdbStream` set from its stream argument when it differs (the value the loader just set on this path), each field with `TdbField_ReadInt` / `TdbField_ReadFloat` (the reader's default) into its row offset, the seek to `g_TdbRowStart + g_TdbRowSize`, `ComponentTable_Set`, and on a new row the generation and `FlagStore_SetBit` (when `0x00cfa58a` is set and the bit isn't −1), as `WeaponThrown_RegisterFields`.
- **Drift guard:** at a type's first row (once per process) the data's `schm` (`g_TdbSchemaFields` / `g_TdbSchemaFieldCount`, the COMP being read; field hash = `Lti_LazyNameHash` of the name, `TdbField_ReadInt`) against the reader: `vr components: WARNING <name>: the data's schm field <hash> (type …) isn't read by the carrier (ignored)` per extra field, `WARNING <name>.<field> isn't in the data's schm: every row reads the carrier's default` per missing one, else `<name>: the data's schm (n fields) matches the reader`.
- **Lookup:** `ComponentStore_Find` (`0x00587d80`) on our store: an object's row, else its template's.
- **Logs:** `vr components: registered <name> (hash …, row … B, … fields): store … id … of …, reader …` at registration; after each TDB load (a MidHook at `0x00464745`) `vr components: TDB loaded: <name> rows … (read …), flag bit …, generation …`. In the patched world `VrSeat` is `flgt` entry 215, `VrSteeringWheel` 216 and `VrWeapon` 217, so those are their bits and the runtime relations take 218–225 (226 of 256 bits used). `VrSlotDisplay` (2026-12-27, the support slot's display, [../support_slot.md](../support_slot.md#assets)) adds one more type; the entries follow the definitions' discovery order (by file name), so it takes 216 and moves `VrSteeringWheel` / `VrWeapon` to 217 / 218, the runtime relations to 219–226 (227 of 256 bits); the TDB-loaded lines show the bits (live check).
- **Without the carrier** the patched `world` loads as described in [What a new component type takes](#what-a-new-component-type-takes): our `COMP` is skipped (no reader) and our `flgt` type reserves its bit, which moves the 8 runtime relations' bits up by one.

## Live (2026-12-27)

- `VrSeat` registered by the carrier, its COMP read through the field-reader path: `TDB loaded: VrSeat rows 28 (read 28), flag bit 215`; template rows answer for the spawned seat objects (the seat view's lookups); no crash across several vehicles.
- `VrSteeringWheel` (11 rows, bit 216) and `VrWeapon` (14 rows, bit 217) load the same way; cars find their wheel (`VrSteeringWheel wheel, radius 0.180 m`), bikes their handlebars (`… handlebars, radius 0.250 m`), guns without a row took the defaults (`no VrWeapon, default two-handed`; since 2026-12-27 every slot gun has a row, 73, and a gun without is logged `ERROR no VrWeapon`); driving, bikes and gunplay as before.

## OPEN

- Live: the drift guard's lines at the first world load (expected: `matches the reader` for all three).
- Live: `VrSeat` since its field became `HasHips` (int, default 1; was `HipsHardpoint`, u32; same size and version, 2026-12-27): `registered VrSeat (hash …, version 1, row 4 B, 1 fields)`, `TDB loaded: VrSeat rows 96 (read 96), flag bit 215`.
- Live: `VrSteeringWheel` (since 2026-12-27): `registered VrSteeringWheel (hash …, version 1, row 12 B, 3 fields)`, `TDB loaded: VrSteeringWheel rows 11 (read 11), flag bit 216` (the base, five wheel sizes, five handlebar sizes), `VrSeat` at bit 215. `VrWeapon` (since 2026-12-27): `registered VrWeapon (hash …, version 1, row 12 B, 3 fields)`, `TDB loaded: VrWeapon rows 14 (read 14), flag bit 217` (the generated one-handed guns; rows 73 expected since every slot gun has one, [../weapons.md](../weapons.md#two-handed-grip-phase-b-built-2026-12-22-not-live-verified)). A version mismatch (a world written with another version: the `COMP` skipped, rows 0) only shows as rows 0.
- Whether the loaded TDB's raw data stays in memory after `Tdb_LoadUcfx` (the resource is resident; the buffer's lifetime is unread).
- `FUN_00674810` (both lists, from `FUN_004f2c80`): what it does with each store (network or save serialization through the generic slots, inferred), and whether it reads `+6` or reaches our stores' generic slots in a way that differs from a stock store's.
- Store vtable slots other than `+0x14` / `+0x30` / `+0x34` are mostly not defined as functions in Ghidra; their roles are inferred from the callers above.
