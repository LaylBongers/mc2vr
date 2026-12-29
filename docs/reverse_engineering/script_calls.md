# Calling Lua from C (engine → script calls)

How the engine's C code runs script functions: by module and function name, through stored callback refs, and deferred to the script system's update. Static, 2026-12-27; plates: `Script_CallModuleFunction`, `Script_PCall`, `Script_DeferCall`, `ScriptSystem_RunDeferredCalls`, `ScriptSystem_Update`, `ScriptRef_Call`, `lua_pcall`, `g_ScriptSystem`. The reverse direction (bindings): [lua_bindings.md](lua_bindings.md). Event subscriptions (`Event.Create`): [script_events.md](script_events.md).

## The state

- One `lua_State` for everything (no per-script states or coroutines in these paths). `g_ScriptSystem` (`0x01174f30`) points at the script system singleton `0x014a4da0`: `+0x10` / `+0x14` the main state (both set right after `lua_open`, where our `Vr` module is registered: [../hooks.md](../hooks.md)), `+0x18` the state the bindings and the by-name callers read: a thread of the main state (`FUN_005a1750`, the system's one-time setup, right after `ScriptSystem_InitLuaState`: `lua_newthread`, pushed as type 8 and kept by `luaL_ref` in the registry), so its own stack; the by-name call sites reset its top to its base (`Script_ResetCallStack` `0x0059dd60`, usually via `Script_PrepareCallState` `0x005a14f0`) before pushing, `+0x1c` the script event manager, `+0xc38` / `+0xc3c` the deferred calls (below).
- Everything below runs on the game thread inside the frame: `InGameShellState_FramePipeline` calls `Player_FrameUpdate` (`0x004c9811`, which itself calls scripts by name) and later `ScriptSystem_Update` (`0x004c9959`, after the camera fill; [player_input.md](player_input.md#frame-order-ingameshellstate_framepipeline)).

## By name: `Script_CallModuleFunction` (`0x005a0cb0`)

- `Module.Func(args)`: EAX = the module name's hash (`Lti_LazyNameHash`, case-folded, the same hash as script file names; e.g. `MrxUtil` `A8395434`), ECX = the function name (C string); stack `(lua_State **pL, int nargs, bool bKeepResults, bool bDeferrable)`, `ret 0x10`; AL = called. The caller pushes the `nargs` arguments first.
- Module not loaded or field not a function: the arguments are popped, AL = 0, nothing else happens. Otherwise the function goes under the arguments and the module table rides along as one extra trailing argument (fixed-arity Lua functions ignore it).
- 117 call sites, the engine's standard channel for telling a script module something: `Player_FrameUpdate` → `MrxUtil.SetBoundaryEffect(bOut, fOpacity)`; `Vehicle_StartHijack` / `LuaVehicle_CancelHijack` → `MrxActionHijack.StartHijack` / `ActionHijackCancel(self)`; an object's ObjectScript callbacks (`OnDeath`, `KilledByPlayer`, with the object's script module hash); saves (`SaveSingleton`, `LoadSingleton`); tutorials (`StartTutorial`); `ScriptSystem_Update`'s own flagged calls (`ResetSingleton`, `SaveComplete`, `Autosave`).

## Protected call and deferral: `Script_PCall`

- `Script_PCall` (`0x0293d000`, behind thunk `0x005a0b40`; relocated plaintext in `.securom`, read with `tools/securom_trace.py`): ECX = nargs, AL = bKeepResults, stack `(pL, bDeferrable)`, `ret 8`. Immediate: `lua_pcall(L, nargs, bKeepResults ? LUA_MULTRET : 0, 0)`; an error object is popped without a message.
- **Deferred:** with `bDeferrable` and outside the drain (`+0xc3c` clear), `Script_DeferCall` moves the function and its arguments from the call state onto the main state's stack (`lua_xmove`, `0x0085d850`) with the count, out of reach of the call sites' resets, `+0xc38` += 1. `ScriptSystem_Update` runs them first thing (`ScriptSystem_RunDeferredCalls`), in order, with `+0xc3c` set (a deferrable call made during the drain runs at once). `Player_FrameUpdate` and most callers pass `bDeferrable = 0` (immediate), resetting the call state stack first via `Script_PrepareCallState` / `Script_ResetCallStack`; a subset of callers (e.g. `FUN_004e1650`, `FUN_004e1b90`, `FUN_004e1e10`, `FUN_004e21d0`) pass `bDeferrable = 1`.
- `lua_pcall` (`0x0085e170`): EAX = L, `[esp+4]` = nargs, EDI = nresults, ECX = errfunc index (0 none); caller cleans; EAX = status.

## Stored callbacks: `ScriptRef_Call` (`0x005a06a0`)

A callback the script handed to C is kept as two registry refs `{function, args table}` and called with its args unpacked, then through `Script_PCall`. Users: every `Event.Create` subscription ([script_events.md](script_events.md)); component-stored callbacks such as the designator callback `LuaAirstrike_EquipDesignator` puts on the weapon ([designators.md](designators.md#activation), [explosives.md](explosives.md)).

## Constraints

- Only from the game thread inside the frame (the state has no lock). Inside `Player_FrameUpdate` an immediate call is what the engine itself does there.
- Re-entry: a call made while a script is already running (from a binding's C code, e.g. inside `Airstrike.EquipDesignator`) nests into that script mid-way. `bDeferrable` moves it to the next `ScriptSystem_Update`, which runs later in the same frame when the call is made from `Player_FrameUpdate`.
- No error reporting: a failed call leaves no trace beyond AL / the return status.

## OPEN

- `0x005a0c20` (module lookup by hash, `.securom` `0x024EB700`) not read.
