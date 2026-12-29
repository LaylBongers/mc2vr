# Interaction providers

The contract between the interaction core and the things the hands handle ([interaction.md](interaction.md)). The weapons provider: [weapons.md](weapons.md).

## Contract (`interaction::Provider`)

Eight virtuals plus a name (a constructor argument, used by the overflow logs). Update thread, inside `step`:

| Call | When | Does |
|---|---|---|
| `serves(situation)` | Every step. | Whether the provider takes part in the frame's situation ([interaction_stage.md](interaction_stage.md)). Weapons: on foot only. A provider takes part only while the hands follow the controllers and it serves the situation; otherwise it sees `frame.active` false. |
| `update(frame, Publisher&)` | Every frame. Again after a hand changed something. | The provider's one state pass. It publishes `add(Interactable)`, `hold(hand, kind, id, prompt_kind, prompt_target)` (prompt_kind 0 = the release would show no prompt), `suspend(hand mask, Suspension, text)`, `claim(Claim)` (a claim on a button, [interaction_input.md](interaction_input.md#claimable-buttons)) and `aim(hand, Aim)` (where the hand's held object would be released: origin, velocity; the aim indicator, [grab_rings.md](grab_rings.md)). When it doesn't take part the pass still runs, for its own upkeep, and the core takes nothing from it. |
| `activate(frame, hand, item)` | Grab press of an empty, unsuspended hand. | Take the hand's candidate. |
| `release(frame, hand, hold)` | Grab release of a holding hand, suspended or not. | Let go. This ends everything the hold was doing, a held trigger included. |
| `hold_update(frame, hand, hold, HandInput)` | Every active frame, per holding hand. Once when its provider stops taking part, for a fire that was down. | The hand's input for what it holds (guns fire). Returns true if it changed what a hand holds. |
| `press(frame, Claim)` | A press of a claimable button its claim won. | The button's action (the body slots: their cycle). Returns true if it changed what a hand holds. |
| `end_frame(frame)` | After the hands, every frame. | Once-per-frame upkeep (stats, logs). |
| `describe(Text, kind, id, buf, n)` | On demand. | `kKind` (kind name for logs), `kPrompt` (a prompt's display text; id = target), `kHand` (a note on hand id for the grip log, e.g. its zone). Returns a static string or `buf`; nullptr = none. |

**One active step:**
1. `update` for every provider (the gather).
2. On the first active frame after inactivity, seed the hands ([interaction_input.md](interaction_input.md)).
3. **Grips**, right hand then left. Per hand, on a grab edge:
   - release while holding → `release`;
   - press with an empty, unsuspended hand → `activate` for its candidate;
   - press with nothing in reach → a log line naming the nearest miss of each kind;
   - press on a suspended hand → ignored and logged.

   After `activate` or `release` the core gathers again, so the other hand sees the new state in the same frame.
4. **Fire:** `hold_update` per holding hand, right then left. If any returned true, the core gathers again.
5. **Buttons:** a press edge of a hand's button goes to that (button, hand)'s winning claim (`press`); if it returned true, the core gathers again.
6. `end_frame`.
7. Prompts, the window stats, the indicator set.

- **Re-gathers only on change.** Nothing else asks a provider for state, so a provider can cache its walks for the pass. The weapons provider keeps the hands' guns and views from its last `update` for `activate`, `release` and `end_frame`.
- **Holds are the provider's truth.** The engine can put things into or out of a hand (loads, scenes, scripts). Providers read them from engine state each pass: the [hand record](weapons.md#the-hand-record) in the items' EquipmentLinks (`weapons::held`), each provider taking only its own sources (the weapons provider the guns, the body slots the secondary and the designator), so no two publish a hold for one hand and provider order doesn't matter. The core reads the holds from each gather and never caches one as truth; it only remembers the hold it last delivered fire to, for the edges.
- **Release is the holder's.** Interactables are what an empty hand can activate. What a release does is the held object's provider's, and the published release preview shows it where it varies (a gun: stow, ammo add, drop); a held item can also publish a label (what it is, shown when there's no release preview).
- **Use is the hand's input on the held object.** Fire is the hand's input for what it holds (`HandInput`: the fire edges, the analog value). A hand holding nothing uses nothing. A hold's identity (kind, id) should stay the same through its use (the secondary slot and the support slot keep the item's id while its projectile is in hand), so the trigger's edges keep reaching it: a changed hold disarms fire.
- **Buttons are claimed, not owned.** A hand's button with a stock meaning (use, the primary button) is the stock command's unless a provider claims it for that hand this frame (a suspended hand's claims are dropped). Providers claim only for a hand holding their item.

## `Interactable`

| Field | Meaning |
|---|---|
| `kind`, `id` | The provider's names for it (kind 0 is reserved). |
| `priority` | The candidate choice. |
| `point` | A world grab point, if any: the indicator ring and the range test. When the grab point varies by hand, this is the representative one. |
| `indicator` | Whether it gets a ring. |
| `indicator_when_active` | The ring only while a hand's grab would activate it (the two-hand support point). |
| `prompt` | Whether grabbing it shows a prompt. |
| `reach` | For logs. |
| `hand[h]` | The provider's activation test: `ok`, the distance to the grab point (the tie-break), and where hand *h* would grab. |
| `provider`, `palm_dist`, `active[h]` | Filled by the core: the nearest unsuspended tracked palm to `point`, and whether this item is hand *h*'s candidate. |

## Per-hand suspension

For hands the engine's input gate has no equivalent for. A provider suspends hands by mask, with a reason (`Suspension`) and a log text; the first provider's reason for a hand wins. While a hand is suspended:
- its presses are ignored and logged;
- it has no candidate and no prompt (its release preview is dropped);
- its palm doesn't count for the indicator range;
- its fire reads as released: a held trigger gets its release edge, and after the suspension it waits for a fresh press;
- a release still goes to the holder.

The other hand carries on. Reasons:
- `kOther`: weapons with no inventory, both hands.

`Result::hand[h].suspended` carries it for readers.

**The designator beside a gun.** One hand keeps its gun while the other holds a designator (the support slot, [support_slot.md](support_slot.md)): it fires, stows, drops and grabs. inv `+0` stays the designator throughout (`weapons::temporary_active`: the trigger module's `make_active` and the reimplemented equip don't take it; the window counts `kept temporary active`), so the HUD keeps the designator. The designator goes into the hand that took the support item and displaces only that hand's gun (`weapons::expect_temporary`). The per-hand busy rule exempts any item a VR hand holds ([the hand record](weapons.md#the-hand-record)), so the gun fires while the laser is held.

## Body zones

`vr/body_zones.{hpp,cpp}`: the head-relative test for interactions that live on the body. `read_view(frame, hand)` gives the hand's palm, and its controller relative to the HMD in the head's yaw frame (x right, y up, z back; STAGE, real metres, so the playspace scale doesn't enter). `shoulder(view)` is the shoulder zone (`kShoulderBelowEyes` 0.30, `kShoulderBehindEyes` 0, `kShoulderReach` 0.85; the side picks right or left). `describe` is the log text. The weapons provider maps right shoulder → slot 1, left → slot 2.
- **Zones from the rig (proposal, not built):** the zones stay in the player's real metres from the HMD by design (comfort, no playspace scale). If slots become visible on the character ([weapons.md](weapons.md#open), slot hardpoints), a zone would be centred on the slot's rig hardpoint taken through the body solve into STAGE, so where the gun hangs and where the hand reaches agree.
