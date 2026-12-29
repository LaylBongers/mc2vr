# VR interactions

One system for everything the tracked hands grab, hold, use and let go of. Providers today: the weapons ([weapons.md](weapons.md)), the body slots ([body_slots.md](body_slots.md): the secondary slot, the support slot), the steering wheel; the in-world PDA and emplaced guns would be providers too. Body and hands: [full_body.md](full_body.md); the actions: [input_injection.md](input_injection.md).

Notes: [interaction_providers.md](interaction_providers.md) (the provider contract, suspension, body zones), [interaction_input.md](interaction_input.md) (the hands' input edges, the claimable buttons), [interaction_stage.md](interaction_stage.md) (where the step runs, situation and gating), [interaction_prompts.md](interaction_prompts.md) (the prompt), [grab_rings.md](grab_rings.md) (the indicator rings).

## Files

- `vr/interaction.{hpp,cpp}`: the core. Engine-agnostic: no game types or calls.
- `vr/interaction_game.{hpp,cpp}`: the game side. It runs the step as a stage of the player update, builds the frame's input with the engine's situation and gating, holds the provider list, and hands the prompt to the game (`on_player_controls`, `on_after_player_update`, `on_context_action`).
- `hooks/interaction.cpp`: the stage's two MidHooks.
- `vr/body_zones.{hpp,cpp}`: where a hand is relative to the head, for providers that live on the body.
- `vr/weapons_provider.cpp`: the weapons provider. Its engine calls are in `vr/weapons.cpp`, through the internal `vr/weapons_engine.hpp`.
- `vr/secondary_slot.cpp`: the secondary slot provider; its engine calls in `vr/secondary_slot_engine.{hpp,cpp}`.
- `vr/support_slot.cpp`: the support slot provider (the player's supports: the display, the selection, the designators; its script side is `MrxVrSupport`).
- `vr/body_slot.{hpp,cpp}`: what the body slots share (links, the slot interactable, the use claim, the by-hand throw).
- `vr/grab_rings.{hpp,cpp}`: the indicators (rings, aim dots).

## Split

- **Providers own the things.** Each frame a provider's one state pass publishes its interactables, what each hand holds of its own (with the release preview), the hands it suspends, its claims on buttons, and where a held object would be released (the aim). It also makes the engine calls behind every decision.
- **The core owns the hands:**
  - the input edges ([interaction_input.md](interaction_input.md));
  - the hold state machine;
  - each empty hand's candidate: the highest priority, then the nearest grab point, ties going to publish order;
  - the prompt across both hands: the one that appeared last;
  - the claimable buttons: each button's winning claim, and whose its press is ([interaction_input.md](interaction_input.md#claimable-buttons));
  - one per-frame `Result`, which the prompt, the logs, the indicators and the pad binding read. The indicator set is published from it for the render thread.
- **Layering.** The core uses no game types or calls. The game side builds the frame's input:
  - the tracked character (player 0's human while `full_body::tracked_character()` is it);
  - its palm hardpoints in the world (`game::human_hardpoint`);
  - the STAGE head and grip poses the body was posed from (`full_body::stage_frame`);
  - the action values, and fire held as a boolean (the pad layer's threshold, byte > 0x80);
  - the claimable buttons held (use: `controls::command_down`), and the STAGE → world rotation (hand aims);
  - the engine's situation and per-action enables ([interaction_stage.md](interaction_stage.md)), which the core sees as an opaque situation id and enable bits.

  Providers live wherever their engine knowledge is.

## Per-frame result (`interaction::result()`)

- **Frame:** `active` (the hands follow the controllers and a provider serves the situation), `character`, `situation`, `enabled`.
- **Per hand:**
  - `grab` held, and `fire` as the hold sees it (masked: suspension, armed);
  - `suspended` (reason and text);
  - `held` (provider, kind, id) and `release` (its preview; none while suspended or grab is disabled);
  - `candidate` (an `items[]` index: what a grab would activate now);
  - `prompt` (the candidate's, or the release preview, else the held object's label);
  - `aim` (the held object's release, for the aim indicator; off while suspended).
- **Buttons** (`button[b]`): `down`, `claimed` + `claim` (the winning one this frame), `taken` (the current press is the claimer's, press through release), `prompt` (the claim's, shown beside the hands' prompt).
- **Shown prompt:** `prompt` and `prompt_hand`, the newest of the two hands' prompts.
- **Items:** every published `Interactable`, with `palm_dist` and `active[h]`. `Result::in_range(item)` selects the indicator set: a ring with a point within `kIndicatorFadeRange` (3 m) of an unsuspended tracked palm.
- **Timing:** once per frame, in the player-level stage. The hand positions come from the last attachment pass, the stage poses from the previous body update.

## Logs

- **Each grab edge:**
  - `interaction: <hand> grip press|release (empty | holding <kind> <id>) | <provider notes> | frame N`. The weapons note: `zone slot N (side) | hand from HMD right … up … back … dist … m (shoulder: up > …, back > …, dist < …)`.
  - A press that activates: `-> <kind> <id> (priority P, d m)`; one that finds nothing: `-> nothing in reach (nearest: <kind> <id> d m (reach r), …)`.
  - `interaction: <hand> grip press ignored: <reason>` (suspended, or `grab disabled by the game (<gate>: <why>)`).
- `interaction: <hand> fire released (the hands stopped following the controllers | its provider doesn't serve the situation)`.
- **Each press of a claimable button:** `interaction: use press -> taken by <provider> <kind> <id> (priority P, hand H)`, `-> no claim: the game's`, or `-> not taken: disabled by the game (<gate>) …`.
- **Overflow** (once per table): `interaction: interactables|providers|prompt kinds overflow (…); the rest is dropped (logged once)`.
- The provider's own lines follow (grabbed, drew, stowed, two-hand grip start…).
- **Every 10 s, per button** (while claimed or pressed): `interaction: use claimed frames= | presses taken= the game's= not taken (disabled)= | aim indicator frames R/L=`.
- **Every 10 s:** `interaction: frames= suspended R/L= | disabled by the game: grab= fire= frames | grip presses R/L= releases= activations= ignored (suspended)=R/L (grab disabled)=R/L | nothing in reach= (nearest beyond reach d m <kind>) | fire held awaiting a fresh press R/L= (fire disabled)=R/L | prompt frames: <kind>=…`.
- **Window reports are poller-safe** (`window_report.hpp`). The report poller only asks; the owning thread logs the window at its next frame point: the step for `interaction:`, `on_before_attachments` for `weapons:`, pass 1 for `grab_rings:`. So counters need no atomics, and a window asked for during a pause is logged when the frames resume.

## OPEN

- **Release into another provider:** no case drops an object into another provider's receptacle; that would be a "socket" kind of interactable tested against the held object.
