# Context actions (the Y prompt)

How the on-foot "press Y to …" prompt is chosen, shown and acted on. Static, 2026-12-22; per-address detail on the Ghidra plates (`Player_SetContextAction`, `ContextActionMessage_*`, `ContextAction_IsVehicle`, the press comment at `0x0069d0f9`). Mod-side use: [../weapons.md](../weapons.md#intent-prompt).

## Offer

- `Player_FrameUpdate` asks each PlayerMode (player `+0x04` list, vtable `+0x08`; on foot the adapter `PlayerModeOnFoot_GetContextOffer` → `PlayerModeOnFoot_GetContextAction`; [player_modes.md](player_modes.md)) for its offer and passes the highest-priority (id, target) to `Player_SetContextAction` (call `0x006a093e`; ESI player, EAX target, stack id). The on-foot mode's weapon offer: [weapon_inventory.md](weapon_inventory.md#vanilla-pickup).
- `Player_SetContextAction` stores player `+0x88` id / `+0x8c` target. When they change, it withdraws the old prompt (`ContextActionMessage_Remove`) and sends the new one (`ContextActionMessage_Send`: text in EDI, `g_ContextActionMessage`, player `+0x1c`, id).

## Ids and text

| id | text (no name / with the target's name) | press |
|---|---|---|
| 1 | Grapple (`[neut]` prefix while player `+0x158` == 0) | grapple |
| 2 | PickupWeapon / PickupWeaponName | `Human_PickupWeapon(h, target, 0)` |
| 3 | TakeAmmo | same as 2 |
| 4, 5 | Subdue, Verify | — |
| 6–12 | Drive / Ride / Pilot / Use / Take / Hijack / Board Vehicle (+Name) | vehicle |
| 13, 14 | ClimbVehicle, EnterVehicle(+Name) | vehicle |
| 15 | ExitVehicle(+Name) | — |
| 16 | the script's text (player `+0x94`) | script |
| 17 | StopGrapple | stop grapple |
| 18 | StowHVT | — |

- **Text is a localization tag**, not display text: `g_ContextActionText[id]` (`0x00dfcd28`, e.g. `[ContextAction.TakeAmmo]`) or `g_ContextActionNameText[id]` (`0x00dfccd8`, e.g. `[ContextAction.PickupWeaponName:[0x%08X]]`). The name is a nested tag of the target's display-name hash (store `0x017bc768` record `+0`); for vehicle ids (`ContextAction_IsVehicle`, native `0x004d47d0`: 6, 7, 8–14) the name subject comes from the VM stub `FUN_0069b720`. The `[neut]` prefix shows the text is a markup stream.
- **No other ContextAction strings fit a weapon stow.** In the exe: the ones above plus `[ContextAction.Carry]` (no reference). The localization files are packed (`English.wad`); their texts and whether the button glyph is part of them aren't readable statically.
- **Expansion** (static 2026-12-22; plates `LocText_Expand`, `LocText_TagHash`, `StringDb_Lookup`, `GuiTranslator_Translate`):
  - `LocText_Expand` copies text outside brackets verbatim and passes markup tags (`[neut]` …) through. A lookup tag `[name-or-0xhash(:arg)*]` becomes `StringDb_Lookup(hash)`, with `%s` / `%d` in the looked-up string taking the args in order (`%s` copies the arg verbatim, nested tags whole). An unknown tag is copied raw.
  - The name hash is `Lti_LazyNameHash` (= `game::bone_name_hash`); a `0x…` name is the hash itself.
  - `GuiTranslator_Translate` (Scaleform translator shape) runs the expander twice, which is how the nested `[0x%08X]` name inside `PickupWeaponName` resolves.
  - **So literal text works:** `"Stow [0x<name hash>]"` shows as "Stow" + the gun's name, untranslated. Used by the VR prompts ([../weapons.md](../weapons.md#intent-prompt)).
  - **Own entries:** `Sys.AddStringDb` (`StringDb_Add`) adds up to 8 overlay databases, but they must exist as `<lang>_<name>` resources. The mod-side route to translated VR strings would be a wrap of `StringDb_Lookup` (cdecl `const wchar_t*(hash)`, one entry, 12 callers) answering our own hashes. Not built.
- **The HUD is a script:** `ContextActionMessage_Send` calls the Lua reference at `g_ContextActionMessage + 0x14` with (text, handle, id); `"SetContextActionMessage"` names the script function. How the script draws the glyph (from the id, or from the localized text) is OPEN.

## Press

`ControllerPlayer_UpdateOnFoot` (`0x0069d0d1`): on a Y press (button 5) it reads `+0x88`/`+0x8c` and switches on the id. Ids 4, 5, 15 and anything ≥ 18 do nothing there, so an id-18 prompt is inert on foot (StowHVT is presumably acted on elsewhere, while carrying an HVT).

Y's other "use" readers (static, 2026-12-23; per-site detail on the Ghidra comments):
- On foot while the human carries something (state `+0x3c` & `0x800`): Y acts on the carried object; Y is also one of a carrying "any button" run.
- `VehicleSeat_UpdateWeapon` (every seat variant's update calls it): Y exits when the seat allows it (`+0x45e`), through VM thunk `0x02565280`. This is the seat's exit; `ExitVehicle` (id 15) is only the prompt.
- The seat variant with vtable `0x00bcdcf0` also dismounts on its own Y or A.
- `PlayerInput_PostButtonEvents` (`0x0053d660`): posts Y's press and release (and seven other buttons') as events through VM thunk `0x02534c30`, presumably how scripts hear the buttons.

## OPEN

- Whether the HUD script shows any text under any id (e.g. id 18 with another action's text), and which glyph it draws. Live 2026-12-22: id 18 with action 2's text showed ("Equip assault rifle"). Whether the script's display path (`_GuiInternal.CallFlashScriptFunction`: one expansion in C, maybe a second in Flash; `_GuiInternal.SetTextText` → VM-protected `TextWidget_SetText`) keeps literal text: the VR prompts' live run answers it.
- `FUN_0069b720`'s role. Its slot resolves to native `0x02508390` (live 2026-12-22, readable statically); calling it from our reimplementation worked through a car enter/exit (no crash).
- **VR drops** (`weapons::on_context_offer`, called by the reimplemented `Player_SetContextAction`): ids 2/3 (vanilla pickup; VR grabs instead). Grapple (1) and vehicle hijack (11) stay stock and keep targeting from the look direction (decided 2026-12-22).
