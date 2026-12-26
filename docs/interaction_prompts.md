# Interaction prompt

How the hands' prompt reaches the game's context-action UI ([interaction.md](interaction.md); the game's mechanism: [reverse_engineering/context_action.md](reverse_engineering/context_action.md)).

- `interaction::on_context_action` is called from the reimplemented `Player_SetContextAction` with the game's offer. `weapons::on_context_offer` has already dropped the vanilla weapon pickup (ids 2/3).
- **The hands' prompt takes the slot only when the game offers nothing** (id 0). It goes in under id 18 with the provider's text ([weapons.md](weapons.md#intent-prompt)). A claimed button's prompt ([interaction_input.md](interaction_input.md#claimable-buttons)) follows it, `"<hand prompt> | <claim prompt>"`, or stands alone ("Trigger: throw [Grenade] | Use: next").
- Any game offer wins (enter vehicle, grapple, exit and so on), and its press works as stock. When the offer goes, the hands' prompt is sent again.
- A changed prompt re-sends even on the same (id, target).
- The prompt only borrows the context-action UI for display; the game's context action ("use") is the separate `use` command ([vr_commands.md](vr_commands.md)), which a claim can take.

## OPEN

- In-world labels drawn by the ring renderer at the grab point or the hand, so the VR hints don't compete with the game's slot.
