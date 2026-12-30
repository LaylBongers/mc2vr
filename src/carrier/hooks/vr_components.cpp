// See vr_components.hpp.

#include "hooks/vr_components.hpp"

#include <windows.h>

#include <array>
#include <cstddef>
#include <bit>
#include <cstring>
#include <utility>

#include "game/animation.hpp"
#include "game/components.hpp"
#include "game/weapons.hpp"
#include "hooks/site.hpp"
#include "log.hpp"

namespace mc2vr::hooks {

namespace {

namespace vc = ::mc2vr::vr_components;
using game::ComponentStore;

// The readers: per type its name, row size and fields {name, float or int read, default bits,
// row offset}. A field the data lacks reads as the default (TdbField_Read*).
struct FieldSpec {
    const char *name;
    bool is_float;
    uint32_t default_bits;
    uint32_t offset;
};
struct TypeSpec {
    const char *name;
    uint32_t row_size;
    const FieldSpec *fields;
    size_t field_count;
};

constexpr FieldSpec kVrDisplayFields[] = {
    {"ScreenHardpoint", false, game::bone_name_hash("HP_VR_Screen"), offsetof(vc::VrDisplay, screen_hardpoint)},
    {"GripHardpoint", false, game::bone_name_hash("HP_VR_Grip"), offsetof(vc::VrDisplay, grip_hardpoint)},
    {"ScreenWidth", true, std::bit_cast<uint32_t>(0.192f), offsetof(vc::VrDisplay, screen_width)},
    {"ScreenHeight", true, std::bit_cast<uint32_t>(0.108f), offsetof(vc::VrDisplay, screen_height)},
    {"Interactive", false, 1, offsetof(vc::VrDisplay, interactive)},
};
constexpr FieldSpec kVrSeatFields[] = {
    {"HasHips", false, 1, offsetof(vc::VrSeat, has_hips)},
};
constexpr FieldSpec kVrSteeringWheelFields[] = {
    {"RimHardpoint", false, game::bone_name_hash("HP_VR_Rim"), offsetof(vc::VrSteeringWheel, rim_hardpoint)},
    {"LockAngle", true, std::bit_cast<uint32_t>(90.0f), offsetof(vc::VrSteeringWheel, lock_angle)},
    {"ControlType", false, static_cast<uint32_t>(vc::ControlType::Wheel), offsetof(vc::VrSteeringWheel, control_type)},
};
constexpr FieldSpec kVrWeaponFields[] = {
    {"OneHanded", false, 0, offsetof(vc::VrWeapon, one_handed)},
    {"SupportStart", true, std::bit_cast<uint32_t>(0.30f), offsetof(vc::VrWeapon, support_start)},
    {"SupportEnd", true, std::bit_cast<uint32_t>(0.85f), offsetof(vc::VrWeapon, support_end)},
};
template <class Row, size_t N>
constexpr TypeSpec spec(const char *name, const FieldSpec (&fields)[N])
{
    return {name, static_cast<uint32_t>(sizeof(Row)), fields, N};
}
constexpr size_t kCount = static_cast<size_t>(vc::Type::Count);
constexpr TypeSpec kTypes[kCount] = {
    spec<vc::VrDisplay>("VrDisplay", kVrDisplayFields),
    spec<vc::VrSeat>("VrSeat", kVrSeatFields),
    spec<vc::VrSteeringWheel>("VrSteeringWheel", kVrSteeringWheelFields),
    spec<vc::VrWeapon>("VrWeapon", kVrWeaponFields),
};
constexpr size_t kMaxRow = 64;   // the reader's row buffer
constexpr bool rows_fit()
{
    for (const TypeSpec &t : kTypes)
        if (t.row_size > kMaxRow || t.field_count > 16) return false;
    return true;
}
static_assert(rows_fit());

SafetyHookInline g_init_hook;
SafetyHookMid g_loaded_mid;

// Per type: the store (a static, as the stock ones), its vtable, the rows the reader has read.
struct Registered {
    alignas(16) ComponentStore store{};
    const void *vtable[game::kComponentStoreVtableSlots] = {};
    bool registered = false;
    uint32_t hash = 0;
    uint32_t rows_read = 0;
    bool drift_checked = false;
};
Registered g_types[kCount];

// `mov eax, imm32; ret`: the stock GetRowSize / GetName bodies.
void *make_stub(uint8_t *&at, uint32_t value)
{
    uint8_t *p = at;
    p[0] = 0xb8;
    std::memcpy(p + 1, &value, 4);
    p[5] = 0xc3;
    at += 8;
    return p;
}

using SeekFn = void(__attribute__((thiscall)) *)(void *stream, int32_t lo, int32_t hi, int32_t origin);
void seek_stream(int32_t pos)
{
    void *stream = game::g_TdbStream::get();
    const auto vtbl = *static_cast<SeekFn *const *>(stream);
    vtbl[game::kTdbStreamSeekSlot](stream, pos, pos >> 31, 1);
}

// The drift guard, at a type's first row: the data's schm (the COMP being read, g_TdbSchemaFields)
// against the reader. A schm field the reader doesn't read is ignored; a reader field the schm
// lacks reads its default. Each logged once per type.
void check_drift(const TypeSpec &t, Registered &r)
{
    r.drift_checked = true;
    const int32_t n = game::g_TdbSchemaFieldCount::get();
    const auto *schm = game::g_TdbSchemaFields::get();
    uint32_t hashes[16];
    for (size_t k = 0; k < t.field_count; k++) hashes[k] = game::bone_name_hash(t.fields[k].name);
    int drift = 0;
    for (int32_t i = 0; schm != nullptr && i < n; i++) {
        const game::TdbSchemaField &f = schm[i];
        bool read = false;
        for (size_t k = 0; k < t.field_count; k++) read = read || hashes[k] == f.hash;
        if (!read) {
            MC2VR_LOG("vr components: WARNING %s: the data's schm field %08X (type %u) isn't read by the carrier "
                      "(ignored)",
                      t.name, f.hash, f.type);
            drift++;
        }
    }
    for (size_t k = 0; k < t.field_count; k++) {
        bool present = false;
        for (int32_t i = 0; schm != nullptr && i < n; i++) present = present || schm[i].hash == hashes[k];
        if (!present) {
            MC2VR_LOG("vr components: WARNING %s.%s isn't in the data's schm: every row reads the carrier's default",
                      t.name, t.fields[k].name);
            drift++;
        }
    }
    if (drift == 0) MC2VR_LOG("vr components: %s: the data's schm (%d fields) matches the reader", t.name, n);
}

// The by-name field reader of kTypes[I] (the stock field readers' shape, e.g.
// WeaponThrown_RegisterFields, in g_TdbFieldReaderMap): each field through TdbField_Read*, the
// stream past the row, the row into the store, a new row's generation and flag bit. The loader
// sets g_TdbStream to the COMP's stream only on that path (Tdb_LoadUcfx 0x00654ba9), the stream it
// also passes here; it is set again from the argument so the field reads never see a stale or
// null one.
template <size_t I>
int __cdecl read_row(uint32_t handle, void *stream, uint32_t)
{
    if (stream == nullptr) return 1;
    if (game::g_TdbStream::get() != stream) game::g_TdbStream::set(stream);
    const TypeSpec &t = kTypes[I];
    Registered &r = g_types[I];
    if (!r.drift_checked) check_drift(t, r);
    alignas(4) uint8_t row[kMaxRow] = {};
    for (size_t k = 0; k < t.field_count; k++) {
        const FieldSpec &f = t.fields[k];
        uint32_t v;
        if (f.is_float) {
            v = std::bit_cast<uint32_t>(game::TdbField_ReadFloat(f.name, std::bit_cast<float>(f.default_bits)));
        } else {
            v = static_cast<uint32_t>(game::TdbField_ReadInt(f.name, static_cast<int32_t>(f.default_bits)));
        }
        std::memcpy(row + f.offset, &v, 4);
    }
    seek_stream(game::g_TdbRowStart::get() + game::g_TdbRowSize::get());
    const uint32_t before = r.store.count;
    game::ComponentTable_Set(&r.store.table_vtable, handle, row);
    if (r.store.count != before) {
        r.store.generation++;
        if (game::g_TdbSetFlagBits::get() != 0 && r.store.flag_bit >= 0) game::FlagStore_SetBit(handle, r.store.flag_bit);
    }
    r.rows_read++;
    return 1;
}

template <size_t... I>
constexpr std::array<game::TdbRowReader, sizeof...(I)> make_readers(std::index_sequence<I...>)
{
    return {&read_row<I>...};
}
const auto kReaders = make_readers(std::make_index_sequence<kCount>{});

bool map_has(const game::TdbMap *m, uint32_t key)
{
    for (uint32_t i = 0; i < m->capacity; i++)
        if (m->keys[i] == key) return true;
    return false;
}

void register_types()
{
    auto *const layout_readers = reinterpret_cast<game::TdbMap *>(game::g_TdbLayoutReaderMap);
    auto *const field_readers = reinterpret_cast<game::TdbMap *>(game::g_TdbFieldReaderMap);
    auto *const versions = reinterpret_cast<game::TdbMap *>(game::g_TdbLayoutVersionMap);
    if (layout_readers->keys == nullptr || field_readers->keys == nullptr || versions->keys == nullptr)
        fatal("vr components: the TDB reader maps don't exist after ComponentSystem_Init");
    auto *stubs = static_cast<uint8_t *>(VirtualAlloc(nullptr, 16 * kCount, MEM_COMMIT | MEM_RESERVE,
                                                      PAGE_EXECUTE_READWRITE));
    if (stubs == nullptr) fatal("vr components: VirtualAlloc for the store stubs failed (%lu)", GetLastError());
    auto *const list = reinterpret_cast<ComponentStore **>(game::g_ComponentStoreList);
    const auto *const stock_vtbl = reinterpret_cast<const void *const *>(game::g_Store_WeaponTrigger_vtbl);
    for (size_t i = 0; i < kCount; i++) {
        const TypeSpec &t = kTypes[i];
        Registered &r = g_types[i];
        r.hash = game::bone_name_hash(t.name);  // Lti_LazyNameHash, as ComponentStores_HashNames
        const int16_t n = game::g_ComponentStoreCount::get();
        if (n < 0 || static_cast<uint32_t>(n) >= game::kComponentStoreListSlots)
            fatal("vr components: the component store list is full (%d)", n);
        for (int16_t k = 0; k < n; k++)
            if (list[k]->name != nullptr && std::strcmp(list[k]->name, t.name) == 0)
                fatal("vr components: a store named %s is registered already", t.name);
        if (map_has(layout_readers, r.hash) || map_has(field_readers, r.hash) || map_has(versions, r.hash))
            fatal("vr components: %s's name hash %08X has a reader already", t.name, r.hash);
        // The vtable: the stock one with our GetRowSize / GetName.
        for (size_t s = 0; s < game::kComponentStoreVtableSlots; s++) r.vtable[s] = stock_vtbl[s];
        r.vtable[game::kStoreGetRowSizeSlot] = make_stub(stubs, t.row_size);
        r.vtable[game::kStoreGetNameSlot] = make_stub(stubs, reinterpret_cast<uint32_t>(t.name));
        // The store: as the stock CRT initializer builds one (FUN_0063f880).
        ComponentStore &s = r.store;
        s.vtable = r.vtable;
        s.flag_bit = -1;
        s.registry_id = -1;
        s.flags = 0;
        s.x0c = 0x100;
        s.x14 = 3;
        s.table_vtable = reinterpret_cast<const void *>(game::kStoreTableVtable);
        s.row_size = static_cast<uint16_t>(t.row_size);
        s.page_shift = 8;
        s.rows_per_page = 0x100;
        s.hash_mul = game::kStoreHashMul;
        s.initial_capacity = 0x100;
        game::ComponentStore_Register(&s);
        s.name = t.name;
        s.name_hash = r.hash;
        // The field reader map only, no layout reader or version: a COMP's nonzero version (the
        // toolchain writes 1) never matches the absent one's 0, so the loader always takes the path that sets g_TdbStream
        // and calls this reader (a layout reader copies raw row bytes at a compiled layout).
        const uint32_t reader = reinterpret_cast<uint32_t>(kReaders[i]);
        game::FUN_00593c10(field_readers, r.hash, &reader);
        r.registered = true;
        MC2VR_LOG("vr components: registered %s (hash %08X, row %u B, %zu fields): store %p id %d of %d, "
                  "reader %p",
                  t.name, r.hash, t.row_size, t.field_count, static_cast<void *>(&s), s.registry_id,
                  game::g_ComponentStoreCount::get(), reinterpret_cast<void *>(kReaders[i]));
    }
    FlushInstructionCache(GetCurrentProcess(), nullptr, 0);
}

uint32_t component_system_init()
{
    const uint32_t ret = g_init_hook.call<uint32_t>();
    register_types();
    return ret;
}

void tdb_rows_loaded(safetyhook::Context &)
{
    for (size_t i = 0; i < kCount; i++) {
        const Registered &r = g_types[i];
        MC2VR_LOG("vr components: TDB loaded: %s rows %u (read %u), flag bit %d, generation %u%s", kTypes[i].name,
                  r.store.count, r.rows_read, r.store.flag_bit, r.store.generation,
                  r.rows_read == 0 ? " — no rows (no COMP of this type in the world)" : "");
    }
}

}  // namespace

namespace vr_components {

const void *find_row(vc::Type type, uint32_t handle)
{
    const size_t i = static_cast<size_t>(type);
    if (i >= kCount || !g_types[i].registered || handle == 0) return nullptr;
    return game::ComponentStore_FindData(&g_types[i].store, handle);
}

}  // namespace vr_components

void install_vr_components()
{
    create_inline(g_init_hook, game::ComponentSystem_Init, reinterpret_cast<void *>(&component_system_init),
                  "ComponentSystem_Init (VR component stores and readers)");
    create_mid(g_loaded_mid, game::kTdbResourceLoadAfterRows, tdb_rows_loaded, "TdbResource_Load rows read (VR components)");
}

}  // namespace mc2vr::hooks
