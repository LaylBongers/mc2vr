# Pad input: logical button layer

How XInput becomes the logical button state the game queries. Static; per-address detail on the Ghidra plates (`Input_*`, `PadState_*`). Movement and look: [player_input.md](player_input.md). How VR input reaches this layer: [../input_injection.md](../input_injection.md).

## Pad state

- **Per pad:** `0x014a2840 + pad*0x80`; the previous frame's copy is at `0x014a2a40`.
  - `+0x00..+0x19`: one analog byte (0–255) per logical id; above 0x80 = down; `[0]` is always 0xff.
  - `+0x1a` any input; `+0x20` pressed this frame, `+0x28` held, `+0x30` released (u64 masks).
- **Frame flow:** `Input_FrameUpdate` (FramePipeline `0x004c9702`) runs:
  1. `Input_PollDevices`: XInput into the raw pad records (stride 0x390, XINPUT_STATE at `+0x35c`);
  2. `PadState_ReadDevice`: the bytes, id i ← binding byte `pad[0x374 + T[i]]`, `T` at `0x00b92a10`, presets at `0x00cf1720 + n*0x19` (XInput preset n = 9, inferred). This is where in-engine rebinding acts;
  3. `Input_MergeKbdMouseToPad`: on its first call per frame (pad 0), ORs DirectInput keyboard and mouse buttons (menu binding slice `0x19..0x22` while `g_MouseInput+0x18 == 2`) into pad 0's logical bytes `0..0x19` and forwards direct PC text input to Flash ([menus.md](menus.md));
  4. the any-input flag `g_PadAnyInput` (`0x014a2830`): any of ids 1..0x19 nonzero, computed only while `0x014a26fc` is set. Read only by `Input_FrameUpdate` and `PadState_UpdateMasks`, where a press without it unlatches the input device (`g_PadInputDevice` = 0);
  5. `PadState_UpdateMasks` (ESI = pad state, one call site `0x004fb723`): masks from the bytes. Reimplemented ([../reimpl.md](../reimpl.md)).

## Binding queries

- A mode queries through a binding `{+8 pad*, +0x10 u64 enable mask}`; the player's is player `+0x38`. Its enable mask is set per PlayerMode before each mode's calls: the mode's claimed ids minus those of higher modes ([player_modes.md](player_modes.md#input-gating-the-binding)). Every query reads nothing (0 / false) without a pad or with the id disabled.
- `Input_GetAxis` (`0x005edbe0`, stdcall `(binding, idPos, idNeg)`, `ret 0xc`, result in **XMM0**): `(byte[idPos] − byte[idNeg]) · (1/255)` (`0x00bac8ac`), so −1..1, when both ids are enabled; id 0x1a as `idNeg` means no negative side and is always enabled. No dead zone of its own. Its tail is SecuROM-mutated (`tools/securom_trace.py` reads it).
- `Input_WasPressed` (`0x004b86d0`) / `Input_WasReleased` (`0x004b8710`): EAX = binding, ECX = id, result in AL: the id's bit in the pressed / released mask.
- `Input_IsDown` (`0x00591520`, mutated body): the held bit, reached through `thunk_Input_IsDown` (`0x004be0a0`, slot `0x024dc9ec`); same convention.
- 146 direct call sites of the four queries in `.text`, all inside functions.

## Stick half-axes

- `PadState_ReadDevice`'s XInput source codes: 0/1 = left stick X −/+ (left/right), 2/3 = left Y −/+ (down/up), 4/5 = right X −/+, 6/7 = right Y −/+. Each half becomes one byte: the magnitude `>> 7`, a **per-axis dead zone** (pad `+0x344`) with the rest rescaled to 0..255, times a sensitivity (pad `+0x33c`), clamped to 255. The DirectInput branch (pad `+0x358` < 0) has the same dead zone.
- Presets 0 and 9 both bind: id 9 ← left X−, 0xa ← left X+, 0xb ← left Y+, 0xc ← left Y−, 0xd ← right X−, 0xe ← right X+, 0xf ← right Y+, 0x10 ← right Y−.
- So `Input_GetAxis(9, 10)` = left − right (positive to the character's left, the model's +X) and `(0xb, 0xc)` = up − down (forward, +Z).

## Logical ids (XInput preset)

| id | button | on-foot use |
|---|---|---|
| 1–4 | D-pad up/down/left/right | 1/2 open the support menu ([support_menu.md](support_menu.md)); 4 = weapon switch when 1–3 aren't down |
| 5 | Y | context action ([context_action.md](context_action.md)) |
| 6 | A | jump |
| 7 | X | reload |
| 8 | B | message `0xbc11e4b7` (melee?) |
| 9–0x10 | stick half-axes | move (9–0xc), look (0xd–0x10) |
| 0x11 | LT | aim mode |
| 0x12 | LB | quick-throw secondary |
| 0x13 | L3 | sprint ([player_input.md](player_input.md#sprint)) |
| 0x16 | R3 | |
| 0x14 | RT | fire |
| 0x15 | RB | weapon switch |
| 0x17 / 0x18 | START / BACK | Pause menu (`GameFlowInGame_CheckPauseStart`) / PDA (`TogglePDA` in `Player_FrameUpdate` when `g_PdaOnSelect != 0`); [menus.md](menus.md) |
| 0x19 | — (unbound on the XInput presets) | held: the move stick's forward axis × 0.4 (a keyboard walk key) |

## OPEN

- What `thunk_FUN_02560140` (slot patched to `0x02507b60`) does with the pad states after the masks.
- Which pad record backs the player's binding.
