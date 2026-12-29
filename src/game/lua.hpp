// The game's Lua 5.1 runtime, as far as the reimplemented bindings touch it
// (docs/reverse_engineering/lua_bindings.md). Layouts from the bindings'
// inline stack writes (static 2026-12-22, LuaHuman_GetAllWeapons
// 0x005bed50): the build's TValue is 8 bytes (lua_Number is a float), its
// stack limit 0x800 slots.
#pragma once

#include <cstddef>
#include <cstdint>

#include "game/function.hpp"
#include "game/global.hpp"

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


// lua_checkstack(L, size) (EAX = size, ECX = L): 0 when the slots would pass
// the 0x800 limit, else grows the stack (luaD_reallocstack) and raises
// ci->top; 1.
inline constexpr Function<int(int size, LuaState *L)> lua_checkstack{"lua_checkstack", 0x0085d7f0u, {EAX, ECX}};
// luaD_reallocstack(L, newsize): ESI = L, cdecl newsize.
inline constexpr Function<void(LuaState *L, int newsize)> luaD_reallocstack{
    "luaD_reallocstack", 0x00868380u, {ESI, STK}};

// Lua: reads the argument at index (1-based) as a boolean into *out (nil and
// false: 0, anything else: 1). ESI = index, EDI = &L, stack = out, ret 4; 0 =
// no such argument or neither boolean nor nil.
inline constexpr Function<int(int index, void *const *lua, uint8_t *out)> LuaArg_GetBool{
    "LuaArg_GetBool", 0x0059f6c0u, {ESI, EDI, STK}, Pops{4}};
// Lua: reads the argument at index as light userdata (tag 2 only) into *out;
// the GUI bindings read widget uIds with it (LuaGuiInternal_SetWidgetVisible
// 0x005b5840: then [[g_GuiMgr+0x68]+0x44][uId], range-checked against +0x4c).
// ESI = index, EDI = &L, stack = out, ret 4; 0 = no such argument or another type.
inline constexpr Function<int(int index, void *const *lua, uint32_t *out)> LuaArg_GetLightUserdata{
    "LuaArg_GetLightUserdata", 0x0059fff0u, {ESI, EDI, STK}, Pops{4}};
// Lua: reads the argument at index as a string into *out (a number is
// converted in place, luaV_tostring; the TString's chars at +0x10). EDI =
// index, EAX = &L, stack = out, ret 4; 0 = no such argument, nil or another type.
inline constexpr Function<int(int index, void *const *lua, const char **out)> LuaArg_GetString{
    "LuaArg_GetString", 0x0059fa30u, {EDI, EAX, STK}, Pops{4}};
// Lua: replaces the top count values (-1: every value above base) with one
// table holding them as its array 1..count (lua_createtable, rawseti).
// EAX = count, stack = &L, ret 4. A native forwarder (0x004957ba) into the
// SecuROM-mutated body at 0x005a1283.
inline constexpr Function<void(int count, void *const *lua)> LuaStack_PackIntoTable{
    "LuaStack_PackIntoTable", 0x005a1260u, {EAX, STK}, Pops{4}};

// ---- the C API (lapi.c; static 2026-12-24, conventions from the disassembly and
// the script system's state setup FUN_005a2c30, which uses all three) ----

inline constexpr int kLuaGlobalsIndex = -10002;  // LUA_GLOBALSINDEX (a literal in FUN_005a2c30)
using LuaCFunction = int(__cdecl *)(LuaState *L);

// lua_pushcclosure(L, fn, n): ESI = L, EAX = n upvalues (popped), stack = fn,
// caller-cleaned. Pushes the closure (tag 6).
inline constexpr Function<void(LuaState *L, int n, LuaCFunction fn)> lua_pushcclosure{
    "lua_pushcclosure", 0x0085dcb0u, {ESI, EAX, STK}};
// lua_setfield(L, idx, k): ESI = L, ECX = idx, EDI = k. t[k] = the top value,
// which it pops (luaV_settable: metamethods apply).
inline constexpr Function<void(LuaState *L, int idx, const char *k)> lua_setfield{
    "lua_setfield", 0x0085def0u, {ESI, ECX, EDI}};
// lua_createtable(L, narr, nrec): ESI = L, stack = narr, nrec, caller-cleaned.
// Pushes a new table.
inline constexpr Function<void(LuaState *L, int narr, int nrec)> lua_createtable{
    "lua_createtable", 0x0085de00u, {ESI, STK, STK}};
// lua_getfield(L, idx, k): ESI = L, ECX = idx, EDI = k (C string). Pushes t[k].
inline constexpr Function<void(LuaState *L, int idx, const char *k)> lua_getfield{
    "lua_getfield", 0x0085dd40u, {ESI, ECX, EDI}};
// lua_rawgeti(L, idx, n): EDI = L, ECX = idx, stack = n (caller-cleaned). Pushes t[n].
inline constexpr Function<void(LuaState *L, int idx, int n)> lua_rawgeti{
    "lua_rawgeti", 0x0085ddd0u, {EDI, ECX, STK}};
// lua_objlen(L, idx): EDI = L, ECX = idx -> EAX length of string/table/userdata.
inline constexpr Function<uint32_t(LuaState *L, int idx)> lua_objlen{
    "lua_objlen", 0x0085daf0u, {EDI, ECX}};
// lua_settop(L, idx): EAX = L, ECX = idx.
inline constexpr Function<void(LuaState *L, int idx)> lua_settop{
    "lua_settop", 0x0085d8a0u, {EAX, ECX}};

// The script system's Lua state setup (FUN_005a2c30, cdecl(system)): the base
// libraries, then every module of the registry 0x00dfc478 (bindings + init
// script). Called once, at 0x005a1797 in FUN_005a1750; the system's +0x10 is
// the lua_State.
inline constexpr uintptr_t kScriptSystemLuaState = 0x10;

// ---- engine -> script calls (docs/reverse_engineering/script_calls.md) ----

// The script system singleton (0x014a4da0 once created; null before).
using g_ScriptSystem = Global<uint8_t *, 0x01174f30u>;
// The state the bindings and the by-name callers use: a thread of the main
// state (lua_newthread in the system's setup FUN_005a1750), its own stack; the
// engine's call sites pass &[g_ScriptSystem]+0x18 as pL.
inline constexpr uintptr_t kScriptSystemCallState = 0x18;

// Script_CallModuleFunction: Module.Func(args) by name. EAX = the module
// name's hash (Lti_LazyNameHash), ECX = the function name; stdcall(pL, nargs,
// bKeepResults, bDeferrable), ret 0x10; AL = called (0: the module isn't
// loaded or the field isn't a function; the arguments are popped). The
// caller pushes the nargs arguments first. bDeferrable: the call waits on the
// main state's stack for the next ScriptSystem_Update (Script_DeferCall).
inline constexpr Function<bool(uint32_t module_hash, const char *function, LuaState **pL, int nargs, int keep_results,
                               int deferrable)>
    Script_CallModuleFunction{"Script_CallModuleFunction", 0x005a0cb0u, {EAX, ECX, STK, STK, STK, STK}, Pops{0x10}};

}  // namespace mc2vr::game
