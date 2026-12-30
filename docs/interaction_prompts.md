# Interaction prompt

How the hands' prompt reaches the game's context-action UI ([interaction.md](interaction.md); the game's mechanism: [reverse_engineering/context_action.md](reverse_engineering/context_action.md)).

- `interaction::on_context_action` is called from the reimplemented `Player_SetContextAction` with the game's offer. `weapons::on_context_offer` has already dropped the vanilla weapon pickup (ids 2/3).
- **The hands' prompt takes the slot only when the game offers nothing** (id 0). It goes in under id 18 with the provider's text ([weapons.md](weapons.md#intent-prompt)). Button claims add nothing to it ([interaction_input.md](interaction_input.md#claimable-buttons)).
- Any game offer wins (enter vehicle, grapple, exit and so on), and its press works as stock. When the offer goes, the hands' prompt is sent again.
- A changed prompt re-sends even on the same (id, target).
- The prompt only borrows the context-action UI for display; the game's context action ("use") is the separate `use` command ([vr_commands.md](vr_commands.md)), whose press a claim for that hand can take.

## What a prompt says

- **Grip actions only where the outcome varies:** an empty hand's candidate (including hovering a body-slot belt item, `"Grab <name>"`), or a holding hand's release preview (`Publisher::hold`'s prompt) where letting go depends on where the hand is. The guns' prompts per situation: [weapons.md](weapons.md#intent-prompt). A body-slot item always goes back to its slot (a live projectile drops), so it has no release preview; while held, its in-world `secondary` or `support` panel carries its identity and status ([hand_panels.md](hand_panels.md)).
- Other buttons' actions (the trigger, the use button) get no text.

## OPEN

- In-world grab prompts drawn by the ring renderer at the grab point or the hand, so VR prompts don't compete with the game's context-action slot.
