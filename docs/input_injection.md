# VR input into the engine

How the motion controllers' input reaches the game. Engine side: [reverse_engineering/pad_input.md](reverse_engineering/pad_input.md) (the logical pad layer), [reverse_engineering/player_input.md](reverse_engineering/player_input.md) (movement and aim).

## Source: OpenXR actions

The actions live on the game's session, synced on the frame thread each frame with the poses ([xr_session.md](xr_session.md#tracking), `vr/tracking.cpp`). Rebinding is the runtime's (SteamVR's binding UI); the localized names are what it shows.

| Action | Kind | Suggested binding (Index, Touch / Vive / simple) |
|---|---|---|
| `grab` "Grab / hold" | per hand (`tracking::Action`) | squeeze value / squeeze click / — |
| `fire` "Fire / use held item" | per hand | trigger value / trigger value / select click |
| `primary` "Use / next held item" | per hand | A (Touch: left X, right A) / menu click / — |
| `move` "Move" | hand-agnostic, two-axis (`tracking::Command`) | left thumbstick / left trackpad / — |
| `turn` "Turn (snap)" | hand-agnostic, two-axis | right thumbstick / right trackpad / — |
| `sprint` "Sprint (click: run until you stop)" | hand-agnostic | left thumbstick click / left trackpad click / — |
| `menu` "PDA (short) / Pause (long) / Menu back" | hand-agnostic | left B (Touch: left Y) / right trackpad click / — |

Hand-agnostic actions have no subaction paths, so the runtime may bind them to either hand. The grip and aim poses are separate pose actions.

## Where each kind enters

The engine's own chain: device read → preset (in-engine rebinding) → logical pad bytes → masks → each mode's binding queries → the mode's controller → character commands and engine calls. The OpenXR actions are already rebound by the runtime, so they don't enter at the pad bytes, where the preset gives a virtual button its meaning per mode: merged there, `move` also steered vehicles, `use` pressed whatever Y means in other modes, and the any-input flag (computed before the merge) had to be patched.

- **Hand interactions** (grab, hold, stow, draw, the support grip, per-hand fire): the interaction system reads `grab` and `fire` and calls the engine functions that own each decision ([interaction.md](interaction.md)). Gated by the mask bits of the gamepad's equivalent ids ([interaction_stage.md](interaction_stage.md)).
- **Game commands** (`move`, `sprint`, and `use` from the hands' `primary`): answers to the engine's binding queries at the call sites where the query already means that command, under the same gate the query applies to the pad ([vr_commands.md](vr_commands.md)).
- **Snap turn** (`turn`): the first-person camera, which owns the view's yaw ([first_person_camera.md](first_person_camera.md)).
- **No pad binding for fire:** each hand's fire fires what that hand holds (a VR slot gun, a body slot's item: [weapons.md](weapons.md#two-hands-open), [body_slots.md](body_slots.md#use)); RT would make the stock controller also pull inv `+0`'s trigger.
- **Menus** ([menus.md](menus.md)): while an interactive menu is active, `vr/vr_menu.cpp` merges `move` (left stick), right `primary` (Confirm A), and `menu` (Back B) into pad 0 inside `PadState_UpdateMasks`, and injects laser-pointer mouse/trigger clicks after `Input_UpdateMouse`. Outside menus, `menu` short-presses `BACK` (PDA) and long-presses `START` (Pause).
- **Gamepad buttons that don't fit VR** stay bound (other modes, e.g. the PDA, read the same pad); their weapon decisions are refused in reimplemented functions instead: the picker (RB, D-pad right) in `Inventory_SwitchPrimary`, the Y pickup in `Player_SetContextAction` ([weapons.md](weapons.md#engine-mapping-plan-from-the-static-re)).

## Mechanics

- `vr/controls.cpp` `on_pad_bytes` runs once per frame from the reimplemented `PadState_UpdateMasks`, for the primary player's pad: it samples the frame's commands (the move stick past its dead zone, the button edges, the snap edge) and merges the RT binding.
- `hooks/controls.cpp` holds the query answers, each with the engine query's signature, redirected at their call sites (`hooks/reimpl.cpp` `kCallSites`, [hooks.md](hooks.md)). Each asks the original first, then adds the VR command when the binding is player 0's (player `+0x38`) and enables the ids, the gate the original applies to the pad.
