# Mod scripts: our versions of the game's Lua modules

The HUD's presentation logic (which widget shows, where) lives in the game's Lua scripts, not in the engine ([reverse_engineering/gui_scripts.md](reverse_engineering/gui_scripts.md)). VR changes to it are made where the original developers would have made them: in the script, against VR state the engine exposes to scripts. This is the script counterpart of [reimpl.md](reimpl.md). Since 2026-12-24.

## The pieces

- **Sources:** `assets/scripts/<Module>.lua`, one per stock module we change (and our own modules, below), named as the scripts import it (`MrxGuiHudReticle`): a faithful transcription of the stock module, with every VR change in a marked region:
  ```lua
  -- mc2vr {
  ...
  -- mc2vr }
  ```
  A change to stock lines is a **replace region**: the new code, then `-- mc2vr stock` and the stock lines it replaces, each commented out (`-- ` after the indentation):
  ```lua
  -- mc2vr {
  return oNewSupport:Commence(false ~= bPull)
  -- mc2vr stock
  -- return oNewSupport:Commence(true)
  -- mc2vr }
  ```
  Stripping a region (`assets::strip_vr`) drops it whole; a replace region leaves its stock lines, uncommented, in its place. So the stripped source is the stock module either way, and a refactor of stock code (a check factored into a function both callers use) needs no copy beside the original.
  Formatted for reading, not on the original source lines: line numbers (in Lua error messages) are ours; everything else matches the stock chunk. A transcription can first be placed line for line (`lua_dis.py compare --debug` identical, as `MrxGuiHudReticle` was), then reformatted.
- **Asset file:** `assets/scripts/<Module>.toml` beside the source: `kind = "script"`, `source = "<Module>.lua"` ([mod_assets.md](mod_assets.md#script)). The file name is the module name; case doesn't matter, since the engine hashes names case-folded (`MrxGuiHudReticle` = `mrxguihudreticle` = `F2030F18`). The name stored in the file (`INFO`, the chunk name) is written lowercase, as in all 240 stock scripts. Our package is searched first, so ours overrides the stock module of that name ([reverse_engineering/asset_pipeline.md](reverse_engineering/asset_pipeline.md#the-mod-package)).
- **Compiler:** `tools/luac` (`mc2vr_luac`, an i686 build run under Wine like `hlslc`) on the vendored Lua 5.1.5 with float `lua_Number` (`vendor/lua-5.1.5/README.mc2vr`). It names the chunk by the bare module name, as the game's chunks are. CMake compiles each script to `build/assets/<module, lowercase>.luac`.
- **Packing:** `src/assets/scripts.cpp` ([asset_library.md](asset_library.md)) wraps the chunk as the game's UCFX script file (`INFO`, `DEPS`, `BINN`) under type `script`, ASET class 35. It rebuilds 603 of vz.wad's 645 distinct script files byte for byte; the others differ only in `INFO`'s unread X hint (42).
- **The `Vr` script module** (`vr/script_api.cpp`): a global table registered right after the game's own modules (`hooks/scripts.cpp`, the return of `ScriptSystem_InitLuaState`, at boot and on each world reload), through the game's Lua C API (`lua_createtable`, `lua_pushcclosure`, `lua_setfield`; `game/lua.hpp`). Functions:
  - `Vr.IsHandAimed(uGun)` → `weapons::hand_aimed`: the HMD is in use and the VR player is on foot, or holds this gun in a tracked hand in a seat.
  - `Vr.SetWidgetLayer(uId, sLayer)` → `gui_layers::set_widget_layer`: the widget's subtree draws into the layer `"gun_left"` / `"gun_right"` instead of the HUD panel; `""` or nil untags. `uId` is the light userdata the GUI bindings take; no results ([gui_layers.md](gui_layers.md)).
  - `Vr.IsActive()` → `gui_layers::active`: widget layers are in use (the HMD in use: the HUD layer).
  - `Vr.SetSupportList(sName, sIcon, sDesignator, sReason, …)` → `support_slot::on_list` (four values per entry, read through `LuaArg_GetString`, which converts numbers; the count from the stack), `Vr.SupportActivated(nHand, bOk, sReason)` → `support_slot::on_activated`: `MrxVrSupport` and the support slot ([support_slot.md](support_slot.md)).
  - `Vr.Log(sText)` → the carrier log as `script: <text>`: our own scripts' errors, which the engine's protected call drops silently ([reverse_engineering/script_calls.md](reverse_engineering/script_calls.md)).
- **Engine-side events:** a script handler only runs when the engine sends its event. Where VR state changes what a handler would decide, the engine sends the event again, like any other change it tracks. Example: our `HudWeapons_PollChanged` ([hud.md](hud.md#reticle)). The event types are a fixed table ([reverse_engineering/script_events.md](reverse_engineering/script_events.md)).
- **The engine telling a module something:** a call by module and function name, the engine's own channel (`Script_CallModuleFunction`, immediate or deferred to the script update: [reverse_engineering/script_calls.md](reverse_engineering/script_calls.md)). Ours is `script_api::call_module`: number arguments, deferred, from the game thread after the `Vr` module exists, each request logged. Used for `MrxVrSupport.Activate` ([support_slot.md](support_slot.md#the-carrier-calls-the-script-the-engines-way)).
- **Our own modules:** a script with no stock module of its name (`MrxVrSupport`) is packed the same way and loaded by an `import` in one of our overrides (in a VR region, so the stripped override still matches stock; its `DEPS` then name it). `check-scripts` reports it as a new module.

## Checking a transcription

`WINEPREFIX=<repo>/.wine build/win32/host/bin/mc2vr_packager check-scripts --game-data <GAME_DIR>/data --luac build/win32/bin/mc2vr_luac.exe` (needs Wine and the built `mc2vr_luac`): each script with its VR regions stripped is compiled and compared with the stock module in `vz.wad`. It compares code, constants, prototype shape, the chunk name, local names with their pc ranges and upvalue names (as `lua_dis.py compare --names`; not line numbers: `lua::Proto` drops the line info), and the generated `INFO`/`DEPS` against the stock file's; exit 1 on a mismatch, naming the first difference (e.g. `main/1 (line 51): local 2: oCrossHairX (pc 47-75) != oCrosshair (pc 47-75)`).

New transcription: `tools/lua_dis.py` disassembles the stock chunk (`<block> <module>`: constants, local names, source lines), and `tools/lua_dis.py compare` reports the first difference. Codegen hints that came up: the original code writes constants first in comparisons (`"Homing" == x`, kept by `EQ`); `>`/`>=` look like flipped `<`/`<=` except when both operands are registers (the load order shows it); a jump's line is the previous block's last token.

## Status

- `MrxGuiHudReticle`: the reticle hidden for hand-aimed guns ([hud.md](hud.md#reticle)). Live 2026-12-24.
- `MrxGuiHudAmmoCountersNew`: one gun counter per hand, each tagged for its hand's gun panel (`gun_right` / `gun_left`, [../src/carrier/vr/gui_layers.hpp](../src/carrier/vr/gui_layers.hpp)) and kept up while the HMD is in use (no fade-out timer, also across an HMD off/on); `Explosives` shares the module and stays on the HUD. `HandleTopLevelInitialization` tells the hands apart by the root's name: `Guns` the right, `Guns Left` the left (both from `MrxGuiHudLayout2`). The left one stays hidden without the HMD. While the HMD is in use both read their hand's engine vars (`<Hand>HandCurrentAmmo` / `StoredAmmo` / `ClipSize`, `u<Hand>HandGun` / `Guid`) in place of `Primary*` / `uNewCurrentGun*`: `_VrHandEvent` copies the event with the stock names refilled, the hand from the root's `CustomData.sVrHand` up the `ParentWidget` chain. The engine sends the gun event when either hand's gun changes, so each widget reading the gun vars (`Guns` / `Guns Left`, `Current Gun`) gets them only when its hand's gun (or guid) differs from the one it last got (`CustomData.uVrShownGun` / `Guid`, reset while the stock vars apply): no switch animation, name or re-show on the other hand's draw. Ammo handlers already compare with what they show. Live 2026-12-24 on the right hand's gun panel; the left counter is untested (OPEN).
- `MrxGuiHudSupportMenu` (the support menu, [reverse_engineering/support_menu.md](reverse_engineering/support_menu.md)): `Trigger`'s checks factored into `CanTrigger` and `TriggerItem` given a `bPull` parameter (replace regions), shared with the VR support slot; imports `MrxVrSupport` and tells it when the widget initialises and when its list changes (`_AddItemToInternalList`, `RemoveItem`, `RemoveAll`); the widget's behaviour is stock ([support_slot.md](support_slot.md#the-script-side)). Transcribed 2026-12-27 from the stock bytecode (79 functions, 2,350 lines; function by function, each compared on its own, then the whole chunk `compare --names` identical); `check-scripts` identical. Not live-verified.
- `MrxVrSupport` (ours, no stock counterpart): the support slot's script side: the list published, `DesignatorOf`, `Activate` through the menu's `CanTrigger` / `TriggerItem` ([support_slot.md](support_slot.md#the-script-side)). Not live-verified.
- `MrxGuiHudLayout2` (the HUD layout, data tables): a second gun counter entry, `Guns Left`, appended to `LocalWidgetList`: a deep copy of the stock `Guns` entry (handlers and data the same) with ` Left` on every widget name, so the stock by-name lookups (`Guns` by the sniper scope, `Current Gun` by the support menu / PDA) still find the stock widgets; `visible = 0`. The stock loader creates it like any layout widget (`ReInit` / `GUIFileLoadedCallback`). Transcribed line for line first (`compare --debug` identical), then reformatted.

Live 2026-12-24: our package's script overrides the stock `resident` copy, and module code resolves the global `Vr` (through `_SYS._MODULEINDEX`, as stock modules reach `pairs` and `Gui`). `ScriptSystem_InitLuaState` runs at boot and again on the world reload (same `lua_State`); `Vr` is registered each time.
