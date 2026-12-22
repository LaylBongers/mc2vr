# Input injection (OPEN — motion controls)

Motion controls are in scope again (2026-12-20; the 2026-10-09 cancellation is reversed). Tracked controllers drive the player's hands and body in first person ([full_body.md](full_body.md)) and the aim ([first_person.md](first_person.md#open)). The facts below were gathered before the cancellation.

- The same hooking rules apply ([hooks.md](hooks.md)); protected code is denser in logic code — hook plaintext call sites, never thunks or protected code (calling thunks is fine, proven).
- Input injection point: `XInputGetState`/`XInputSetState` import stubs `0x00a64d56`/`0x00a64d5c` (plaintext thunks). No dedicated input-update call exists (state-stack flow — [main_game_loop.md](reverse_engineering/main_game_loop.md)). Marshal motion poses to the main thread at a defined frame point.
- Controller input source (exists): OpenXR actions on the game's session, synced on the frame thread each frame; grip and aim poses for both hands, no buttons yet ([xr_session.md](xr_session.md#tracking)). Buttons join the same action set. Game-side injection: the logical pad-state bytes, merged in a reimplemented `PadState_UpdateMasks` ([pad_input.md](reverse_engineering/pad_input.md)); weapon use is in [weapons.md](weapons.md).
- Resolve the idle-reset buffer pair (`0x017d30e8` count/array, `0x00f7fb90` 0x1000 buffer) before designing input injection.
- Gameplay object models (player/camera/weapon, G-engine classes) need mapping via the [vtables recipe](reverse_engineering/vtables.md) — workload, not risk.
