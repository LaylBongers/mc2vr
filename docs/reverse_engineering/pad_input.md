# Pad input: logical button layer

How XInput becomes the logical button state the game queries. Static, 2026-12-22; per-address detail on the Ghidra plates (`Input_*`, `PadState_*`). Movement and look: [player_input.md](player_input.md). Mod-side injection: [../input_injection.md](../input_injection.md).

## Pad state

- **Per pad:** `0x014a2840 + pad*0x80`; the previous frame's copy is at `0x014a2a40`.
  - `+0x00..+0x19`: one analog byte (0–255) per logical id; above 0x80 = down; `[0]` is always 0xff.
  - `+0x1a` any input; `+0x20` pressed this frame, `+0x28` held, `+0x30` released (u64 masks).
- **Frame flow:** `Input_FrameUpdate` (FramePipeline `0x004c9702`) runs:
  1. `Input_PollDevices`: XInput into the raw pad records (stride 0x390, XINPUT_STATE at `+0x35c`);
  2. `PadState_ReadDevice`: the bytes, id i ← binding byte `pad[0x374 + T[i]]`, `T` at `0x00b92a10`, presets at `0x00cf1720 + n*0x19` (XInput preset n = 9, inferred);
  3. `PadState_UpdateMasks` (ESI = pad state, one call site `0x004fb723`): masks from the bytes.
- `PadState_UpdateMasks` is reimplemented (the VR buttons merge there, [../input_injection.md](../input_injection.md)).
- **Queries** (EAX = binding `{+8 pad*, +0x10/+0x14 enable mask}`, ECX = id): `Input_WasPressed`, `Input_IsDown`, `Input_WasReleased`. The player's binding is player `+0x38`. Its enable mask is set per PlayerMode before each mode's calls: the mode's claimed ids minus those of higher modes ([player_modes.md](player_modes.md#input-gating-the-binding)). `Input_GetAxis` (`0x005edbe0`) reads a stick half-axis pair the same way (id 0x1a = no negative side).

## Logical ids (XInput preset)

| id | button | on-foot use |
|---|---|---|
| 1–4 | D-pad up/down/left/right | 4 = weapon switch when 1–3 aren't down |
| 5 | Y | context action ([context_action.md](context_action.md)) |
| 6 | A | jump |
| 7 | X | reload |
| 8 | B | message `0xbc11e4b7` (melee?) |
| 9–0x10 | stick half-axes | move (9–0xc), look (0xd–0x10) |
| 0x11 | LT | aim mode |
| 0x12 | LB | quick-throw secondary |
| 0x13 / 0x16 | L3 / R3 | |
| 0x14 | RT | fire |
| 0x15 | RB | weapon switch |
| 0x17 / 0x18 | START / BACK | — / PDA |

## OPEN

- What `thunk_FUN_02560140` (slot patched to `0x02507b60`) does with the pad states after the masks.
- Which pad record backs the player's binding.
