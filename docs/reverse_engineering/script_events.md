# Script events (`Event.Create`, `Event.Post`)

How scripts subscribe to engine and script events and how the engine fires the callbacks. Static, 2026-12-27; plates: `g_ScriptEventTypes`, `LuaEvent_CreateCommon`, `ScriptEventMgr_FindOrCreatePublisher`, `ScriptEventMgr_Update`, `ScriptEventQueue_Post`. The call mechanics: [script_calls.md](script_calls.md).

## Types

- `g_ScriptEventTypes` (`0x00d11270`): 44 rows `{name, publisher factory, bucket}`; the row index is the `Event.<Type>` number. Object events (0–13: `ObjectHealth`, `ObjectDeath`, `ObjectProximity`, …), GUI events (14–29: `GuiUpdate`, `GuiWeaponEquippedUpdate`, `GuiSupportMenuEnter`, `GuiGameStateChange`, …), `TimerRelative` 30, `ContextAction` 33, `Button` 39, `ScriptEvent` 42, `WeaponEvent` 43. The table is fixed, with no free row.
- Script use (all 240 scripts): `Create` 408, `TimerRelative` 198, `CreatePersistent` 73, `ObjectHibernation` 63, `Post` 50, `ScriptEvent` 31, `Button` 9, ….

## Subscribe and fire

- `Event.Create(type, tFilter, fCallback, tArgs)` / `CreatePersistent` → `LuaEvent_CreateCommon`: refs the callback and args, and `ScriptEventMgr_FindOrCreatePublisher` makes one publisher object per subscription (init from the filter, e.g. `{player, 'rtrigger', 'press', true}` for `Button`, `{'mpPlayerJoin'}` for `ScriptEvent`). `Event.Delete` drops it. The HUD's var-publishing objects are these publishers ([../hand_panels.md](../hand_panels.md)).
- `ScriptEventMgr_Update` (from `ScriptSystem_Update`, once a frame): per bucket, it reads the engine queue that feeds it (e.g. `EventQueue12/16/28/36`) and offers each record to each subscription: vtable `+8` test, `+0xc` publish (sets the event vars), then the callback through `ScriptRef_Call`. A one-shot subscription is released after it fires.
- So engine events reach scripts one frame-step later, on the game thread, in `ScriptSystem_Update`. The engine has no event type for mod-defined requests.

## `ScriptEvent` (script to script)

- `Event.Post(sName, tArgs)` → `LuaEvent_Post`: the name's hash and a registry ref of `tArgs` go onto the ScriptEvent queue (`0x017b9f00`, 8-byte `{hash, ref}` records; posted by `ScriptEventQueue_Post`, a thunk into SecuROM-mutated code). The bucket-`0x10` subscriptions whose name matches fire next update; the args refs are released after.
- The only poster is `LuaEvent_Post`: the engine's C code posts no ScriptEvents (its own notifications go through `Script_CallModuleFunction`, [script_calls.md](script_calls.md)). Examples: `PDA Open` / `PDA Close`, `mpPlayerJoin`, `Support Menu Open`.

## OPEN

- `FUN_005eacf0` (touches the ScriptEvent queue's reader mask and lock fields) not read; the posting routine's body (`.securom` `0x024FC130` onwards).
