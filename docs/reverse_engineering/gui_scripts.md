# GUI scripts (the HUD's Lua side)

The HUD is built and driven by compiled Lua scripts. The engine widgets ([gui_widgets.md](gui_widgets.md)) have no names: names, the layout tree and the show/hide logic exist only in Lua. Bindings: [lua_bindings.md](lua_bindings.md).

## Where they are

- **Format:** Lua 5.1 bytecode (`\x1bLuaQ`), with int, size_t and instruction all 4 bytes and **lua_Number = float (4)**, compiled with debug info (local names, source lines; the chunk name is the bare module name, lowercase in all 240; `import` names are mixed case, e.g. `MrxGuiHudReticle`, and resolve through the case-folded hash). Stock `luac5.1 -l` refuses these chunks; `tools/lua_dis.py <block.bin> list | <chunk>` lists them with constants and locals resolved. Extract blocks first with `tools/wad_extract.py` ([wad_format.md](wad_format.md)). The opcodes are stock 5.1: Lua 5.1.5 with float numbers reproduces the chunks byte for byte (`mrxguihudreticle`).
- **`vz.wad` `blocks\VZ\resident_P000_Q3.block`** (26.8 MB unpacked, 240 chunks): the game's scripts, including every `mrxguihud*` element module (`mrxguihudreticle`, `mrxguihudammocountersnew`, `mrxguihudradar`, …) and `mrxguibase`.
- **`vz.wad` `blocks\VZ\guilayouts_P000_Q3.block`:** the layouts `mrxguihudlayout2` (the in-game HUD), `mrxguibinocularslayout`, `mrxguisatellitelayout`, `mrxguipdalayout`.
- **`shell.wad` `blocks\Shell\resident_P000_Q3.block`:** the shell / menu scripts (`mrxgui`, `mrxguimanager`, `mrxguibase` too, the shell layouts).

## Script files and loading

- A script file (type `script` `42498680`, ASET class 35) is a UCFX tree read by `ScriptResource_Load`:
  - `INFO`: u8 5, u16 name length, the name + NUL, u16 X, u8 Y. Y = the number of `inherit()` calls (240 of 240). X ≈ the number of distinct globals the main chunk assigns, import targets excluded (the exact rule is open: 603 of 645 files rebuild byte for byte); no plaintext reader of X or Y.
  - `DEPS` (absent when empty): u8 n, n hashes of the lowercased `import`/`inherit` targets, one per call in code order, repeats kept (645 of 645 distinct script files in vz.wad). The loader requests each.
  - `BINN`: the Lua chunk.
- Resolved by name through the packages, newest first, like every resource ([asset_pipeline.md](asset_pipeline.md#packages)). Writer: `src/assets/scripts.cpp` ([../mod_scripts.md](../mod_scripts.md)).
- **The Lua state:** `ScriptSystem_InitLuaState` (at boot and again on the world reload, same `lua_State`; live 2026-12-24) opens the base libraries, nils `dofile` & co., and registers every module of the registry `0x00dfc478`: its binding table goes through a SecuROM-mutated walker (thunk `0x005a2fc0`), then its init script (embedded Lua source) runs. The first init script defines the module system: `import(name)` = `_SYS._IMPORT(getfenv(2), name)` (each module gets its own environment, metatable `__index = _SYS._MODULEINDEX`), `inherit`, `dynamic_import`.
- The Lua C API is compiled in (lapi.c around `0x0085d000`): `lua_pushcclosure`, `lua_setfield`, `lua_createtable`, `lua_checkstack` named; register-passed `L` (ESI), see the plates.

## Layouts

- A layout chunk imports its element modules (`import 'MrxGuiHudReticle'`) and fills `LocalWidgetList` with nested widget tables: `name`, design rect `x1/y1/x2/y2` (640×480), colour levels, `Horizontal/VerticalAnchor`, `visible`, `WidgetType` (`image`, `text`, `sprite`, …), `texture`, `EventHandlers` (event name → module function), `GuiInitialization`, `Children`.
- `MrxGuiBase` (`mrxguibase`) instantiates them: `_GuiInternal.CreateWidget` / `CreateImageWidget` → `BasicData.uId`, `AddWidgetChild` for the tree, and the Lua indices `WidgetNameIndex` / `GetWidgetByName`.
- `SetVisible` = `_GuiInternal.SetWidgetVisible(uId, b)`. It recurses into the Lua children only when `_GuiInternal.nVersion` is nil; the init script sets it to 2, so child visibility is the engine's.

## Engine → script events

The engine publishes named vars and then an event that the widgets' `EventHandlers` receive (the GUI rows of the script event types, [script_events.md](script_events.md)). For example, the reticle-state object's `Reticle_UpdateState` publishes `GuiWeaponEquippedUpdate` with `sReticleType`, `uReticleTexture`, `bReticleCrosshair`, … (plates: `Reticle_UpdateState`, `ReticleState_Create`, `HudWeapons_PollChanged`).

## The reticle (`mrxguihudlayout2`, `MrxGuiHudReticle`)

- Subtree `reticle` (centre-anchored) → `reticle image` (texture `reticle_bullets`, later the gun's `uReticleTexture`) with the target-health ring and `Weapon Crosshair`; also `Stinger Reticle` (lock-on) and `Laser Reticle` (designator progress).
- `HandleReticleGunSwitchEvent` (on `reticle image`): `sReticleType` `'Normal'` → visible (texture, crosshair, health style); `'None'` or `'Homing'` → hidden. The stinger / laser elements have their own handlers.
- Our version: `assets/scripts/MrxGuiHudReticle.lua` ([../hud.md](../hud.md#reticle)).

## OPEN

- The other `mrxguihud*` modules aren't read yet (read: the support menu, [support_menu.md](support_menu.md); the shell, pause, PDA and NPC/shop/garage menus and `MrxGuiBase` focus stack, [menus.md](menus.md)); the same route (layout → module handlers → engine event vars) applies.
