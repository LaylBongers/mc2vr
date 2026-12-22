// The game's Lua 5.1 runtime, as far as the reimplemented bindings and the
// census touch it (docs/reverse_engineering/lua_bindings.md). Layouts from the
// bindings' inline stack writes (static 2026-12-22, LuaHuman_GetAllWeapons
// 0x005bed50): the build's TValue is 8 bytes (lua_Number is a float), its
// stack limit 0x800 slots.
#pragma once

#include <cstddef>
#include <cstdint>

#include "game/function.hpp"

namespace mc2vr::game {

struct LuaValue {
    uint32_t value;  // +0 handle (light userdata), float bits (number), GC object pointer
    int32_t tt;      // +4 type tag
};
static_assert(sizeof(LuaValue) == 8);
inline constexpr int32_t kLuaNil = 0, kLuaBoolean = 1, kLuaLightUserdata = 2, kLuaNumber = 3, kLuaString = 4,
                         kLuaTable = 5;

struct LuaCallInfo {
    LuaValue *base;  // +0
    LuaValue *func;  // +4
    LuaValue *top;   // +8
};

struct LuaState {
    uint8_t header08[8];
    LuaValue *top;         // +0x08 first free slot
    LuaValue *base;        // +0x0c the running function's first argument
    uint8_t pad10[4];
    LuaCallInfo *ci;       // +0x14
    uint8_t pad18[4];
    LuaValue *stack_last;  // +0x1c
    uint8_t pad20[0xc];
    int32_t stacksize;     // +0x2c
};
static_assert(offsetof(LuaState, top) == 0x08 && offsetof(LuaState, ci) == 0x14 &&
              offsetof(LuaState, stack_last) == 0x1c && offsetof(LuaState, stacksize) == 0x2c);
inline constexpr int kLuaMaxCStack = 0x800;  // the build's LUAI_MAXCSTACK

// Lua 5.1 Table (read by the census only): array part.
namespace lua_table {
inline constexpr uintptr_t kArray = 0x0c;      // LuaValue *
inline constexpr uintptr_t kSizeArray = 0x1c;  // int
}  // namespace lua_table
// TString: the characters follow the 16-byte header.
inline constexpr uintptr_t kLuaStringChars = 0x10;

// lua_checkstack(L, size) (EAX = size, ECX = L): 0 when the slots would pass
// the 0x800 limit, else grows the stack (luaD_reallocstack) and raises
// ci->top; 1.
inline constexpr Function<int(int size, LuaState *L)> lua_checkstack{"lua_checkstack", 0x0085d7f0u, {EAX, ECX}};
// luaD_reallocstack(L, newsize): ESI = L, cdecl newsize.
inline constexpr Function<void(LuaState *L, int newsize)> luaD_reallocstack{
    "luaD_reallocstack", 0x00868380u, {ESI, STK}};
// luaL_where(L, level) (EAX = L, EDX = level): pushes "chunk:line: " of the
// function at that call level (1 = the caller of the running C function), or
// "" when unknown.
inline constexpr Function<void(LuaState *L, int level)> luaL_where{"luaL_where", 0x0085f2c0u, {EAX, EDX}};

// Lua: reads the argument at index (1-based) as a boolean into *out (nil and
// false: 0, anything else: 1). ESI = index, EDI = &L, stack = out, ret 4; 0 =
// no such argument or neither boolean nor nil.
inline constexpr Function<int(int index, void *const *lua, uint8_t *out)> LuaArg_GetBool{
    "LuaArg_GetBool", 0x0059f6c0u, {ESI, EDI, STK}, Pops{4}};
// Lua: replaces the top count values (-1: every value above base) with one
// table holding them as its array 1..count (lua_createtable, rawseti).
// EAX = count, stack = &L, ret 4. A native forwarder (0x004957ba) into the
// SecuROM-mutated body at 0x005a1283.
inline constexpr Function<void(int count, void *const *lua)> LuaStack_PackIntoTable{
    "LuaStack_PackIntoTable", 0x005a1260u, {EAX, STK}, Pops{4}};

}  // namespace mc2vr::game
