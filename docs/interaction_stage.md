# Interaction stage: where it runs, situation and gating

Where the interaction step runs in the player update and what it reads from the player's modes ([interaction.md](interaction.md); the modes: [reverse_engineering/player_modes.md](reverse_engineering/player_modes.md)).

## Where

- The hands are a player-level primitive, the same on foot, in a seat or with the PDA open, so the step is one stage of the player update, like the context offer, the aim ray and the mode-change drain.
- `Player_FrameUpdate` for player 0, right after its prologue (`0x006a071b`, EDI = player; `hooks/interaction.cpp`), ahead of its early exits (no character, the camera-slot checks): it runs on every player update, inactive without a character. `PlayerList_FrameUpdate` updates every player slot each pipeline frame, and no pipeline path reaches the weapon system without it.
- The mode list and its masks are settled there (mode changes are queued and drained by `Player_ApplyModeChanges` after the aim ray), so the gate is computed by the engine's rule before the modes' controls pass uses it. And a grab or draw is in inv `+0` before `ControllerPlayer_UpdateOnFoot` reads it (stance, reload). Between the player-list loop head and this point only the camera-slot check, player `+0x18` and the PDA toggle run; nothing touches the inventory.

## Situation

`interaction_game.cpp` `read_modes` passes it in `Frame::situation`: the base mode, matched by vtable: OnFoot, VehicleEnter, Vehicle; none when the list has no base mode. For a seat, `situation_detail()` also has the vehicle (mode `+0x0c`) and the seat controller's vtable (mode `+0x14`: which `VehicleSeatController_Create` variant). Providers declare the situations they serve (`Provider::serves`).

## Gating

`Frame::enabled`: the ids the base mode's controls see this frame, by `Player_UpdateModeControls`'s rule. Walk the list in order; each mode with a nonzero mask (vtable `+0x3c`, low dword) sees mask & ~(the union of the masks above). While `+0x244` (input enabled) is 0, all low ids count as claimed. A mode with mask 0 inherits the binding mask as it stands. On foot, `+0x463` (in the PMC) ANDs in `0xff89fe3f`, as `PlayerModeOnFoot_UpdateControls` does for the controller. `situation_detail().mask` is the same mask for other readers (the snap turn, [first_person_camera.md](first_person_camera.md#snap-turn)).

- **The mapping:** grab, draw, stow and the support grip follow RB (`0x15`), fire follows RT (`0x14`), a claim on the use button follows Y (`5`, the stock use's own id), and the support slot takes part only while D-pad up (`1`, the support menu's opener) is seen ([support_slot.md](support_slot.md#the-provider-vrsupport_slot)). So the hands are gated like the gamepad's equivalent buttons: binoculars disable both (they claim RT/RB); the PDA disables fire while `+0x4a` = 0 (it claims RT then) and never disables grab (it doesn't claim RB); cinematic mode and the Null mode disable both (they claim 1–0x16); `SetInputEnabled(false)` disables everything; the PMC (HQ) disables both.
- **Not engine-gated:** whether the hands follow the controllers (`Frame::active`, the body tracked); "no inventory"; emptying the hands at a scene start (`DisableWeapons`, cinematic entry: [weapons.md](weapons.md#scenes)).
- The VR actions aren't logical pad ids ([reverse_engineering/player_modes.md](reverse_engineering/player_modes.md#extra-logical-ids-for-vr-actions) has what extra ids would take).

## Logs

- **Situation:** `interaction: situation <old> -> <new> (base mode <name> <ptr>[, vehicle <h>, seat controller vtable <vt>]; its controls see <mask>)`, on a change (a seat change too).
- **Gates:** `interaction: grab (RB)|fire (RT)|use (Y)|support menu (D-pad up) enabled` / `disabled: <why>`, on a change of state or reason. Reasons: `no base mode`, `player input disabled`, `claimed by <modes>` (e.g. `binoculars`, `pda`, `cinematic`), `not the base mode's`, `base mode claims nothing (inherited mask)`, `PMC strip`.
