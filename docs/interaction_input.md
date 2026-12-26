# Interaction input edges

How the interaction core turns the `grab` and `fire` actions into per-hand edges ([interaction.md](interaction.md); the actions: [input_injection.md](input_injection.md)).

- **Grab:** hysteresis on the analog value, closing above 0.6 and opening below 0.35.
- **Fire:** the game side passes `fire_down` (the pad layer's held threshold, byte > 0x80) and the analog value. Per hand, the core keeps whether fire is *armed*:
  - disarmed when the hand's hold changes (a grab, a draw, a support start, the engine's doing), while the hand is suspended, and on reactivation;
  - re-armed once the trigger is open.

  Fire reaches the hold only while armed, so a trigger held through a grab doesn't fire until it's let go and pressed again. The old hold's trigger is released by `release`, not by an edge to the new hold.
- **Disabled by the game** (`Frame::enabled`, [interaction_stage.md](interaction_stage.md)): fire disabled reads as released, like a suspension: a held trigger gets its release edge, and after the gate opens it waits for a fresh press. Grab disabled: presses are ignored and logged, a release still goes to the holder, and the hand has no candidate, prompt or rings. A grip squeezed through the gate doesn't grab when it opens (no new press edge).
- **Deactivation** (the hands stop following the controllers, or the hold's provider doesn't serve the new situation: a seat, a load): a fire that was down gets its `released` edge, on the hold it was last delivered for, through `hold_update` (log `interaction: <hand> fire released (…)`). Then the hand's fire state resets; when no provider takes part, the hands' whole state resets.
- **Reactivation:** on the first active frame the grab state is seeded from the current input. A grip still squeezed (above the open threshold) counts as held, not pressed. Fire starts disarmed.

## Claimable buttons

Hand-agnostic commands that already have a stock meaning, which a provider can take over while its claim stands (`interaction::Button`; today `kUse`, the game's context action, [vr_commands.md](vr_commands.md#use)).
- **Input:** `Frame::button[b]`, the command's sampled state (`controls::command_down`), whoever it goes to.
- **Claims:** published each pass (`Publisher::claim`: the button, the hand it's about or none, a priority, the provider's kind/id, a prompt). The highest priority wins (publish order breaks a tie); a suspended hand's claims are dropped. The winner is `Result::button[b].claim`.
- **Each button has its gate** (`kButtonAction[b]`, a `kAction*` bit of `Frame::enabled`: use → `kActionUse` = pad id 5, Y, by the engine's rule, [interaction_stage.md](interaction_stage.md#gating)); a new button names its own.
- **A press** (edge): with a claim, and the button's gate open, it's **taken**: the claimer's `press` runs, and the press stays taken through its release (the release frame included). Without a claim, or with the gate shut, it's the game's: a claim appearing while the button is held doesn't take the held press.
- **The stock side** (`vr/controls`): the game's queries of the command (pressed, held, released) don't see a taken press (`interaction::button_taken`). Readers ahead of the player update (if any: the script button events' place in the frame is unknown) use the last step's claim as the prediction.
- **Prompt:** the claim's prompt goes beside the hands' prompt in the one prompt slot ([interaction_prompts.md](interaction_prompts.md)); none while the button's gate is shut.
