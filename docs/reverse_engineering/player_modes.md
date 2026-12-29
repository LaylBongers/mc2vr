# Player modes: the per-situation controls

How the player record dispatches control by situation (on foot, entering a vehicle, a seat, PDA, binoculars, cinematic) and gates the pad per mode. Static, 2026-12-22; per-address detail on the Ghidra plates (the contract on `PlayerModeOnFoot_vtbl`, `Player_UpdateModeControls`, `Player_ApplyModeChanges`, `PlayerModeOnFoot_UpdateControls`, `PlayerModeVehicle_UpdateControls`, `VehicleSeatController_Create`). Pad layer: [pad_input.md](pad_input.md). Cameras: [camera_classes.md](camera_classes.md). Mod-side use: [../interaction.md](../interaction.md).

## List and queue

- **The modes live in a list** at player `+0x04` (next at mode `+0x08`), sorted by vtable `+0x38`, highest first. Every situation has exactly one base mode; overlays sit above it.

  | mode (vtable) | `+0x38` | input mask `+0x3c` |
  |---|---|---|
  | Pda (`0x00bce648`, satellite map) | 24 | `0x0049ffe2`, or `0x0059ffe2` (+RT) while `+0x4a` = 0 |
  | PDA-like, no static reference (`0x00bce540`) | 23 | `0x0049ffe2` |
  | Debug (`0x00bce598`) | 22 | `0x0049ffe2` |
  | PdaMenu (`0x00bce5f0`, dialog/support menus) | 21 | its `+0x10/+0x14` (`0x007ffffe` dialog / `0x00101ffe` support) |
  | Binoculars (`0x00bce6f8`) | 20 | `0x007e1fee` / `0x006e1f6e` |
  | Null (`0x00bce858`) | 19 | `0x007ffffe` |
  | Script = cinematic (`0x00bce6a0`) | 18 | `0x007ffffe` |
  | OnFoot (`0x00bce750`) | 14 | `0x027ffffe` |
  | Vehicle (`0x00bce800`) | 13 | `0x007ffffe` |
  | VehicleEnter (`0x00bce7a8`) | −1 | 0 |

- **Changes are queued.** `Player_PushMode` (OnEnter, then queue as an add) and `Player_RemoveMode` (queue as a remove, with child modes) write player `+0x1c0[+0x1bc]`, bit *i* of `+0x1e0` = add. `Player_ApplyModeChanges` drains it after the aim ray in `Player_FrameUpdate`: link, unlink, `Player_SelectViewMode` (player `+0x08` view owner, reticle offset `+0x114/+0x118`), destroy. Mode updates push inline the same way.
- **Base-mode transitions** (event-driven, in each mode's `+0x0c` Update, which returns 0 to be removed): `Player_Init` / `Player_AttachCharacter` queue Null → Null's Update → OnFoot → event 2 → VehicleEnter (event 1/7 → OnFoot, 3/0xb → Vehicle); event 3 straight to Vehicle; Vehicle's Update → OnFoot or another Vehicle (seat change). So in a seat the on-foot mode and its controller don't exist.
- Cinematic mode (`Player_SetCinematicMode`) pushes Script *above* OnFoot; OnFoot keeps running ([weapon_inventory.md](weapon_inventory.md#scene-starts-static-2026-12-22)).

## The contract

Slots: `+0x04` UpdateControls, `+0x08` context offer (→ priority, out id/target; [context_action.md](context_action.md)), `+0x0c` Update (→ keep), `+0x10` OnEnter, `+0x14` OnExit, `+0x18` type hash, `+0x20/+0x24` view priority/object, `+0x28/+0x2c` a float/priority into player `+0x18`, `+0x38` list priority, `+0x3c` input mask, `+0x40/+0x44` reticle offset/priority. Full list on the `PlayerModeOnFoot_vtbl` plate.

## Input gating (the binding)

- The player's binding is player `+0x38` (`+0x40` pad state, `+0x48/+0x4c` enable mask = binding `+0x10/+0x14`); `Input_WasPressed/IsDown/WasReleased/GetAxis` test `1 << id` against it.
- **Each mode sees only the buttons it claims that no higher mode claimed.** Before each mode's calls `Player_FrameUpdate` writes the enable mask = mask(mode) & ~(union of the masks above). A mode with mask 0 inherits the previous mode's. While player `+0x244` (input enabled, `LuaPlayer_SetInputEnabled`) is 0, all low-dword bits count as claimed: no mode sees anything.
- **Two passes per frame:** `Player_UpdateModeControls` (first; each mode's `+0x04` with the mask, high dword forced 0), then the offer/Update loop (mask recomputed, both dwords).
- **On foot:** `PlayerModeOnFoot_UpdateControls` (`+0x04`) runs `ControllerPlayer_UpdateOnFoot` (the component at mode `+0x18`, vtable `0x00bce518` `+0x0c`, thiscall(component, human, binding, dt, x)). While player `+0x463` (`LuaPlayer_SetInPmc`) it also clears A, X, B, LT, LB, RT, RB, R3 (mask `0xff89fe3f`) for the call.
- **Menu modes ([menus.md](menus.md)):** `PlayerModePdaMenu` (`player+0x1a4`) is constructed exclusively by `Player_SetPdaMenuMode` (mutated native behind `thunk_Player_SetPdaMenuMode`), called by the Lua globals `Lua_GuiSetDialogBoxMode` (`maskLo = 0x007ffffe`, `flag18 = 1` — Pause, PDA, NPC dialogs/shops/garage/transit) and `Lua_GuiSetSupportMenuMode` (`maskLo = 0x00101ffe`, `flag18 = 0` — Support Menu). `PlayerModePda` (`player+0x1a8`, `Player_SetPdaMapMode`) is used only for satellite airstrike targeting (`mrxsupportdesignatorsatellite`), not the PDA's Flash map tab.
- **Consequences:** cinematic mode leaves the on-foot controller id 0x19 only (Script claims 1–0x16); binoculars take RT/RB/Y; satellite `PlayerModePda` takes the sticks and Y, and RT only while `+0x4a` = 0; `PlayerModePdaMenu` in dialog mode claims ids 1–0x16 (leaving START/BACK open); the PMC flag takes the combat buttons.
- **Mod use:** the VR interaction stage runs at `Player_FrameUpdate` right after its prologue (`0x006a071b`), ahead of its early exits, and reads the base mode and its mask by the rule above ([../interaction.md](../interaction_stage.md#where)).

## Seats

- PlayerModeVehicle: `+0x0c` its event subscription (not the vehicle handle, corrected 2026-12-23), `+0x10` the vehicle camera, `+0x14` the seat controller. The events that drive enter/seat/exit: [vehicle_occupancy.md](vehicle_occupancy.md).
- `PlayerModeVehicle_OnEnter` builds the seat controller with `VehicleSeatController_Create` (a ControllerPlayer variant chosen by the vehicle's component types: 7 vtables `0x00bcdc30…0x00bcdcf0`, same layout as the on-foot one) and the vehicle camera.
- `PlayerModeVehicle_UpdateControls` (`+0x04`) calls its `+0x0c`(human, binding, dt, x). The variants read sticks/buttons and call `VehicleSeat_UpdateWeapon`; `VehicleSeatControllerGun_vtbl` (`0x00bcdc90`) is that update alone (the fallback when no listed component matches: a gun-only seat, presumably emplacements).
- PDA / binoculars build their own variant (`0x00bcdd10`, update `0x0069b160`).

## Extra logical ids (for VR actions)

- Masks and the digital queries are 64-bit, but the pad state has analog bytes for ids 0–0x19 only (`+0x1a` any-input; `+0x1b..+0x1f` unknown, maybe free; from `+0x20` the masks), `Input_GetAxis` uses id 0x1a as its "no negative axis" sentinel, and the controls pass zeroes the high dword. So at most 5 new ids (0x1b–0x1f) would be visible to a controller, digital only unless those bytes prove free, and no vanilla mode claims them: every mask (`+0x3c`) and the PMC clear would need extending for them to be gated.

## OPEN

- Which component store each seat-controller variant stands for: static 2026-12-23, `VehicleSeatController_Create`'s stores are the controller components Car `0x017bbf98`, Tank `0x017bc038`, Heli `0x017bc0d8`, LW `0x017bc088`, Boat `0x017bbfe8`, Ladder `0x017bc128` (the same stores `PlayerModeVehicle_CreateCamera` picks the camera by, [camera_classes.md](camera_classes.md#vehicle-camera-presets)); which vtable each gets is still to map.
- `+0x28/+0x2c` → `[0x01174cdc]+0x3c`'s meaning; `+0x34`'s.
- Whether `+0x1b..+0x1f` of the pad state are written anywhere.
