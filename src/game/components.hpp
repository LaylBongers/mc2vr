// The component stores and their TDB readers (docs/reverse_engineering/component_stores.md):
// the store object's layout, registration, the reader maps ComponentSystem_Init builds, the
// field reads a row reader makes and the row insert.
#pragma once

#include <cstddef>
#include <cstdint>

#include "game/function.hpp"
#include "game/global.hpp"

namespace mc2vr::game {

// A component store: a 0x50-byte C++ static per component, built by a CRT dynamic initializer
// (FUN_0063f880 for WeaponTrigger: the values below) and ComponentStore_Register'ed. The row
// table (`table`, the ComponentTable_* functions' EDI) starts at +0x18.
struct ComponentStore {
    const void *const *vtable;  // +0x00: 20 slots, generic but +0x30 GetRowSize / +0x34 GetName
    int16_t flag_bit;           // +0x04: the type's flgs bit; -1 until the flgt reader assigns it
    int16_t registry_id;        // +0x06: -1; ComponentStore_Register sets it
    uint32_t flags;             // +0x08: bit 0 relation, bit 3 runtime-only, 0x10/0x20/0x40 runtime flag-bit classes
    uint32_t x0c;               // +0x0c: 0x100
    uint32_t name_hash;         // +0x10: ComponentStores_HashNames at each TDB load
    uint32_t x14;               // +0x14: 3
    const void *table_vtable;   // +0x18: 0x00bc5fe8, shared by every store
    uint32_t count;             // +0x1c: rows
    uint32_t capacity;          // +0x20: slots (0 until the first insert)
    uint16_t row_size;          // +0x24
    uint16_t page_shift;        // +0x26: 8
    uint32_t rows_per_page;     // +0x28: 0x100
    uint32_t hash_mul;          // +0x2c: 0x9e3779b9
    uint32_t x30;               // +0x30: +1 per insert of a new handle
    uint32_t *keys;             // +0x34: handle per slot, -1 empty
    uint8_t **pages;            // +0x38
    const char *name;           // +0x3c
    uint32_t initial_capacity;  // +0x40: 0x100: the first insert's allocation
    uint32_t x44;
    uint32_t generation;        // +0x48: +1 per new row
    uint32_t x4c;
};
static_assert(sizeof(ComponentStore) == 0x50);
static_assert(offsetof(ComponentStore, table_vtable) == 0x18 && offsetof(ComponentStore, name) == 0x3c &&
              offsetof(ComponentStore, generation) == 0x48);
inline constexpr size_t kComponentStoreVtableSlots = 20;
inline constexpr size_t kStoreGetRowSizeSlot = 0x30 / 4;
inline constexpr size_t kStoreGetNameSlot = 0x34 / 4;
inline constexpr uintptr_t kStoreTableVtable = 0x00bc5fe8u;
inline constexpr uint32_t kStoreHashMul = 0x9e3779b9u;
// A stock store vtable to clone (WeaponTrigger's; every store vtable holds the same functions but
// +0x30 / +0x34).
inline constexpr uintptr_t g_Store_WeaponTrigger_vtbl = 0x00bbe688u;

// ComponentStore_Register: EAX = store; appended to g_ComponentStoreList (flags bit 3 clear).
inline constexpr Function<void(ComponentStore *store)> ComponentStore_Register{"ComponentStore_Register",
                                                                              0x0064a6e0u, {EAX}};
using g_ComponentStoreCount = Global<int16_t, 0x01175058u>;
inline constexpr uintptr_t g_ComponentStoreList = 0x00edaec8u;  // ComponentStore *[512]
inline constexpr uint32_t kComponentStoreListSlots = 512;

// ComponentSystem_Init: once, from FUN_00672d70 (system descriptor slot 0x00bcd258); allocates
// the reader maps, then tail-jumps to TdbRegistry_RegisterReaders. No inputs, plain ret.
inline constexpr uintptr_t ComponentSystem_Init = 0x0064a9e0u;

// The TDB reader maps {u32 capacity (0x200), u32 count, values*, keys*} keyed by component name hash
// (slot = hash % capacity, linear probe, key 0 = empty). Per stock component: a fixed-layout reader
// (copies the row's raw bytes at the compiled struct layout), the info version that layout matches,
// and a by-name field reader (TdbField_Read* through g_TdbStream) for any other version.
struct TdbMap {
    uint32_t capacity;
    uint32_t count;
    uint32_t *values;
    uint32_t *keys;
};
inline constexpr uintptr_t g_TdbLayoutReaderMap = 0x017bfb58u;   // value: the fixed-layout reader
inline constexpr uintptr_t g_TdbFieldReaderMap = 0x017bfb6cu;    // value: the by-name field reader
inline constexpr uintptr_t g_TdbLayoutVersionMap = 0x017bfb80u;  // value: the info version of that layout
// The maps' insert (TdbRegistry_RegisterReaders' helper): ESI = map, stdcall(key, &value), ret 8.
// No duplicate check.
inline constexpr Function<void(TdbMap *map, uint32_t key, const uint32_t *value)> FUN_00593c10{
    "FUN_00593c10", 0x00593c10u, {ESI, STK, STK}, Pops{8}};

// A row reader: called by Tdb_LoadUcfx once per id of a row group, the stream at the row.
using TdbRowReader = int(__cdecl *)(uint32_t handle, void *stream, uint32_t link_child);

// Field reads of the current COMP's row: EDX = the field name (hashed), the default on the stack
// (caller pops); the value converted from the schm type, the default when the schema lacks it.
inline constexpr Function<int32_t(const char *name, int32_t def)> TdbField_ReadInt{"TdbField_ReadInt", 0x00656180u,
                                                                                  {EDX, STK}};
inline constexpr Function<float(const char *name, float def)> TdbField_ReadFloat{"TdbField_ReadFloat", 0x00656290u,
                                                                                {EDX, STK}, RET_XMM0};
using g_TdbRowStart = Global<int32_t, 0x00edb6c8u>;   // the row's stream position
using g_TdbRowSize = Global<int32_t, 0x00edaabcu>;    // the current schm's row size
using g_TdbStream = Global<void *, 0x00edb6d8u>;      // the stream; vtable +0x1c seek
inline constexpr size_t kTdbStreamSeekSlot = 0x1c / 4;  // thiscall(stream; i64 pos (lo, hi), origin 1)
using g_TdbSetFlagBits = Global<uint8_t, 0x00cfa58au>; // readers set the flag bit of a new row when nonzero
// The schm of the COMP being read (the TdbField_Read* lookups): 16-byte fields {type, name hash
// (Lti_LazyNameHash), ?, offset (u16 at +0xc)}, and their count.
struct TdbSchemaField {
    uint32_t type;
    uint32_t hash;
    uint32_t x08;
    uint32_t offset;
};
static_assert(sizeof(TdbSchemaField) == 16);
using g_TdbSchemaFields = Global<const TdbSchemaField *, 0x00edb6dcu>;
using g_TdbSchemaFieldCount = Global<int32_t, 0x00edb6e0u>;

// ComponentTable_Set: EDI = store + 0x18, stdcall(handle, row) ret 8: finds or inserts the
// handle's slot (growing the table) and copies row_size bytes; returns the slot's row.
inline constexpr Function<void *(void *table, uint32_t handle, const void *row)> ComponentTable_Set{
    "ComponentTable_Set", 0x0064a570u, {EDI, STK, STK}, Pops{8}};
// FlagStore_SetBit: cdecl(handle, bit).
inline constexpr Function<void(uint32_t handle, int32_t bit)> FlagStore_SetBit{"FlagStore_SetBit", 0x00665500u,
                                                                              {STK, STK}};

// TdbResource_Load right after Tdb_LoadUcfx (its `call ComponentRegistry_AssignRuntimeFlagBits`):
// the TDB's rows are in the stores.
inline constexpr uintptr_t kTdbResourceLoadAfterRows = 0x00464745u;

}  // namespace mc2vr::game
