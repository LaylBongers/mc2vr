# VR game commands

The hand-agnostic OpenXR commands (`tracking::Command`) and the engine queries they answer. How they reach the engine: [input_injection.md](input_injection.md). Code: `vr/controls.cpp` (the frame's sample, the sprint toggle), `hooks/controls.cpp` (the answers).

## Move

- Answers `ControllerPlayer_UpdateOnFoot`'s move-stick reads, `Input_GetAxis(9, 0xa)` and `(0xb, 0xc)`, at both of its read sites ([reverse_engineering/player_input.md](reverse_engineering/player_input.md#move-path-all-plaintext)): the pad's axis plus the command's, clamped to ±1, when both ids are enabled.
- A radial dead zone of 0.15, the rest rescaled to 0..1: the engine's dead zone is its device read's ([reverse_engineering/pad_input.md](reverse_engineering/pad_input.md#stick-half-axes)), which the command doesn't pass through, and OpenXR runtimes don't reliably apply one.
- Head-relative: the controller turns the vector by the rendered camera's heading, which carries the HMD.
- On foot only: vehicles never see it.

## Use

- Answers the id-5 (Y) queries that mean "use" ([reverse_engineering/context_action.md](reverse_engineering/context_action.md#press)):
  - on foot: the context action (vehicles, pickups, script actions such as leaving the HQ), Y while carrying, the carrying "any button" run;
  - `VehicleSeat_UpdateWeapon`'s seat exit, and the dismounting seat variant's Y;
  - `PlayerInput_PostButtonEvents`' press and release (the button events scripts hear).
- The pad's edge or the command's: down above 0.5, edges sampled once per frame. Id 5's other queries (binoculars, the PDA) aren't answered.
- **Claimable:** the command is also an interaction-system button (`Button::kUse`, [interaction_input.md](interaction_input.md#claimable-buttons)). While a provider's claim took its press (the belt: a hand at or holding a belt item cycles the secondaries, [belt.md](belt.md#cycle-the-use-button)), these queries don't see that press, its holding or its release; otherwise use is the stock context action. The pad's own Y is never claimed.

## Sprint

- Answers the on-foot controller's L3 queries, `Input_WasPressed(0x13)` and `thunk_Input_IsDown(0x13)` ([reverse_engineering/player_input.md](reverse_engineering/player_input.md#sprint)). A click latches the engine's sprint, which ends when the character stops or raises its weapon.
- **Toggle:** a click while the engine's sprint flag is set ends the sprint. The engine has no command for it, so the mod adds a character command, sprint off (`game::char_cmd::kSprintOff` = `0x101`), posted with `CharCmdQueue_Post` as the controller posts its sprint and applied by the reimplemented dispatch of `HumanPhysics_ApplyCommand` (clears the flag, [reimpl.md](reimpl.md)).
  - The click is resolved once in the frame's sample: sprinting (the flag read from the VR player's human actor as the dispatch last saw it, within 2 frames) posts sprint off, and the click is withheld from the L3 queries, the held one included, until the stick is released (the held query re-posts the sprint every frame); otherwise the click is the L3 press that starts it.
- **Shooting ends it:** the VR gun's trigger module posts the stock stance raise on every held frame its gun can fire, and on dry fire ([weapons.md](weapons.md)); the engine clears the sprint flag while the stance is raised ([reverse_engineering/human_physics.md](reverse_engineering/human_physics.md#sprint)). The click latches once, so the sprint stays off until the next click (on the gamepad the held L3 re-posts it after shooting; the VR stick held down through the shooting does the same). Grabbing, stowing, drawing, the support grip and the designator don't raise the stance.
- **Crouching ends it:** while crouched (the crouch capsule's switch) the physical crouch (`vr/crouch`) ends the sprint through the same path (`controls::end_sprint`: sprint off, the button withheld until released), every frame, so it stays off until the next click ([room_scale.md](room_scale.md#height-and-capsule)).
- The L3 block's start condition checks only the pad's RT/LB/LT, so a click while a VR trigger is held starts the sprint, and the next held frame's stance raise ends it.

## Turn

Snap turn in the first-person camera ([first_person_camera.md](first_person_camera.md#snap-turn)); the frame's snap edge is sampled with the commands.

## Not bound

Jump, crouch, reload, melee, the PDA and the menu.

## Log

Every 10 s: `controls: frames=… | move out of dead zone …, answered on-foot reads … | use presses …, answered …, withheld (claimed) … | sprint presses …, answered …, turned off … | snap turns … (taken …, gated …, … deg) | right fire -> RT (right hand: stock item) down …`.
