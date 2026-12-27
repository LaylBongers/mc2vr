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

- **`ComponentSystem_Init`** (`0x0064a9e0`), once, through `FUN_00672d70` (system descriptor `0x00bcd258`, called from `GameState3_Update`): allocates three maps `{u32 capacity 0x200, u32 count, values*, keys*}` (key = component name hash, 0 empty, linear probe): `g_TdbReaderMap` `0x017bfb58`, `g_TdbAltReaderMap` `0x017bfb6c`, `g_TdbVersionMap` `0x017bfb80`; then `TdbRegistry_RegisterEnums` (the code's enum types) and `TdbRegistry_RegisterReaders` (inline inserts, one reader and one expected version per component).
- **At a `COMP`'s `info`** (`Tdb_LoadUcfx` `0x00654af6`): expected = `g_TdbVersionMap[hash]` (absent: 0). Version equal (or CHDR bit 2) → `g_TdbReaderMap`, else `g_TdbAltReaderMap`; no reader → the `COMP` is skipped.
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

## OPEN

- Whether the loaded TDB's raw data stays in memory after `Tdb_LoadUcfx` (the resource is resident; the buffer's lifetime is unread).
- `FUN_00674810` (both lists, from `FUN_004f2c80`): what it does with each store (network or save serialization through the generic slots, inferred).
- Store vtable slots other than `+0x14` / `+0x30` / `+0x34` are mostly not defined as functions in Ghidra; their roles are inferred from the callers above.
