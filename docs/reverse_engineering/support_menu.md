# Support menu: the list, the selection, opening and the trigger

How the stock game holds the supports a player can call in (airstrikes, supply and vehicle drops, the helicopter pickup, mission freebies) and how the 1/2 (D-pad) menu picks and fires one. Static, 2026-12-27, from the scripts in `vz.wad` `resident` (`tools/lua_dis.py`, [gui_scripts.md](gui_scripts.md)) and the exe; plates: `GuiGameStateEvent_Queue`, `GuiGameStateEvent_PushArgs`, the pre-comments in `ControllerPlayer_UpdateOnFoot` at `0x0069d079` / `0x0069cf8c`. What a fired entry does: [designators.md](designators.md). Engine → script calls: [script_calls.md](script_calls.md).

## The list lives in the menu widget

- **Module `MrxGuiHudSupportMenu`**, the `Support Menu` widget of `mrxguihudlayout2` (left side, `EventHandlerFile`), state in its `CustomData`: `tItemList` (1-based), `nSelectedItemIndex`, `nNumberOfItems`, `tPendingItemQueue`, flags `bEnabled` (open), `bSuspendInput` (an animation runs; set by a scroll or a trigger), `bShootingGalleryMode`. No engine-side list: the engine only knows the menu as a game state (below).
- **An entry** (`CreateInternalListItem`): `sName`, `sIcon` / `sLitIcon` (default `HUD_ICON_support_crate`), `oSupport` (a support module instance, [designators.md](designators.md#support-modules)), `fTrigger` = `TriggerItem`, `tCallbackData` = `{oSupport}`.
- **Filled by:** the PDA's equip slots (`mrxguipda`, `CustomData.tEquippedSupport`: stockpiled supports the player puts into the menu) and mission freebies (`MrxSupportData._AddFreebie` → `Hud.SupportMenu:AddItem{sName, sIcon, oSupport, bAnimate}`); `RemoveItem` / `RemoveAll` the reverse; `HudInterface.SupportMenu` (`mrxguiinterface`) is the facade. Network adds/removes: `Net.SendEvent_AddSupportItem` / `RemoveSupportItem`.
- **The catalogue** is `MrxSupportData.tSupportData` (built in `Init`): key → `sName`, `sDescription`, `sIcon`, `nMaxStock`, `nCashCost`, `nFuelCost`, `sType` (`Airstrike`, `Supply`, `Heli`, `Light`, `Heavy`, `Civilian`, `Boat`), `oSupport`. Counts are `MrxPmc.GetSupportQty(name)` (stockpile), `GetFreebieQty(name)`, plus `GetCashQty` / `GetFuelQty`.
- **The HUD display** (`_SetDisplayInformation`, `_UpdateDisplayedText`, `_UpdateStatusDisplay`) shows the selected entry and its neighbours (`tDisplayList` 1–4, the selected one at 3) with icons, the count from `MrxPmc`, cash and fuel (`money`, `fuel` widgets).

## Opening: an engine game state

- `ControllerPlayer_UpdateOnFoot`: D-pad up (id 1) or down (id 2) pressed, unless the human's action state is one of six excluded states or flag `0x200` → `GuiGameStateEvent_Queue(player, 'SupportMenu' C549813F, 'Enter' 9DA97065)`. On the PC the 1/2 keys are those ids.
- The queue reaches the widgets as `GuiGameStateChange` (`GuiGameStateEvent_PushArgs`: state and action as strings). `_HandleGameStateChangeEvent`: `('SupportMenu', 'Enter')` → `Open`, `'Exit'` → `Close`.
- `Open` refuses while the PDA widget is active or an input animation runs; with no items it only shows cash and fuel. Otherwise `bEnabled`, `MrxGuiBase.GetControlFocus(menu)`, event `Support Menu Open`.
- In a `[rec+0x3c] & 0x800` state the controller instead posts `SupportMenu`/Exit (unless ids 1 and 2 pass `thunk 0x0069b910`) and routes the other combat buttons to `FUN_004fa000` (OPEN).

## Input while open: the menu's own `ControllerInput`

`HandleInputEvent` (the widget's `ControllerInput` handler, focus only), on `tEvent.ButtonPress` (the logical ids of [pad_input.md](pad_input.md#logical-ids-xinput-preset), `MrxGuiBase.Joystick`):
- D-pad up (`BUTTON_PAD1_U` 1) → `_ScrollDown`, D-pad down (2) → `_ScrollUp`: `nSelectedItemIndex ± 1` through `WrapIndex` (wraps 1..n, no skip rule: empty entries stay; nothing with ≤ 1 item). A press during an animation is buffered (`nBufferedInput`).
- A (`BUTTON_PAD2_D` 6) or RT (`BUTTON_ALT2_1` 0x14) → `Trigger`.
- D-pad left/right or any other press → `Close`.

## Trigger

`Trigger` on the selected entry: refuses (silently) when fuel is short (unless `bUnrestrictedByFuel`), when neither a freebie, the cash cost nor a stockpile count covers it, in shooting-gallery mode, or on `oSupport:GetDenialCondition()`. Then `fTrigger(oSupport)` = `TriggerItem`: `oNew = oSupport:Create(uOwner)`, name and costs copied, `oNew:Commence(true)`; `Close`, `bSuspendInput`, sound `ui_HUD_Support_Select`, the flying icon. **Nothing is paid here**: the cost is taken when the designation completes ([designators.md](designators.md#completion)).

## Rules and widget

What a second front end can call as is, and what lives only in the widget module (`MrxGuiHudSupportMenu`):

| piece | where | kind |
|---|---|---|
| catalogue, costs | `MrxSupportData.tSupportData` (`Init`); `oSupport:GetFuelCost` / `GetCashCost` / `GetSupportName` | data |
| counts | `MrxPmc.GetSupportQty` / `GetFreebieQty` / `GetCashQty` / `GetFuelQty` | data |
| what gets offered | the PDA's equip slots (`MrxGuiPda`), freebies (`MrxSupportData._AddFreebie` / `_RemoveFreebie`), network (`MrxSupport.SynchNetAddItem` / `RemoveItem`), all through `HudInterface.SupportMenu` → the widget's `AddItem` / `RemoveItem` / `RemoveAll` | rules, but the resulting list is held by the widget |
| the list and its order | `CustomData.tItemList` / `nNumberOfItems` / `nSelectedItemIndex`; `_AddItemToInternalList` inserts at the selection; `AddItem` queues adds during animations (`tPendingItemQueue`) | widget |
| can it fire now | `Trigger`: fuel (unless `bUnrestrictedByFuel`), then a freebie count (else the cash cost) or the stockpile count, the shooting gallery (`SetShootingGalleryMode`, stockpiled entries only), `GetDenialCondition()` (AA level at the designator's `sAATestLevel`, a hostile faction, recruit rearming); silent refusals | widget code over data. A second copy for the status icons (`_UpdateStatusDisplay`, every 0.5 s while idle: disabled, fuel, zero, denial; no cash check) |
| fire | `TriggerItem(oSupport)`: `Create`, name and costs copied, `Commence(true)` | widget module, but uses no widget state |
| which designator | each support module's `Create`; the helicopter pickup's swim rule sits in `MrxSupportTransit.Commence` (swimming → `SetDesignator(MrxSupportDesignatorFlare)`), with no getter | support rules, applied on `Commence` |
| activation, completion, payment | `MrxSupport.Commence`, `MrxSupportDesignator.Commence`, `MrxSupportManager` (`CurrentlyEquippedSupport`, `CompleteDesignation`), `MrxSupport.BeginSupportSequence` ([designators.md](designators.md)) | support rules |
| presentation | opening on the `SupportMenu` game state, scrolling, `Close`, `bSuspendInput`, the `Current Gun` animation suppression, `ui_HUD_Support_Select`, the flying icon, `Support Menu Open` / `Close` events | widget |

- **Stock precedent for a second front end:** the PC port's support quick slot, `MrxGuiPda.EnableQuickSlot(sId)` (`LTI…` names; its caller isn't in the exe's plaintext or the scripts). It uses the `Support Menu` widget only as the list store (`GetWidgetByNameAndOwner('Support Menu', owner)`, `RemoveItem` / `AddItem` of the slot's entry) and fires on its own: `Create`, `SetSupportName` / `SetFuelCost` / `SetCashCost`, `Commence()`. It skips all of `Trigger`'s checks.
- **To share with another front end**, the widget-only parts would be: `Trigger`'s checks as a function `(oSupport, bShootingGalleryMode) → nil | reason` (reasons as the status icons name them: `fuel`, `cash`, `zero`, `disabled`, the denial string); `TriggerItem` with `bFireImmediately` as a parameter (it returns `Commence`'s result); the designator an entry would equip, `(oSupport, uCharacter) → template name | nil` (`GetDesignator().sDesignationType`, the transit swim rule repeated); and read access to the widget's list (`tItemList` entries `{sName, sIcon, oSupport}`, the shooting-gallery flag) or a notification from `_AddItemToInternalList` / `RemoveItem` / `RemoveAll`.

- The VR front end ([../support_slot.md](../support_slot.md)) takes the quick slot's route for the list (the widget as a read-only store, notified from `_AddItemToInternalList` / `RemoveItem` / `RemoveAll`) and fires through the menu's own rules: our override factors Trigger's checks into `CanTrigger` and gives `TriggerItem` a `bPull` parameter (replace regions, [../mod_scripts.md](../mod_scripts.md#the-pieces): stripped, the stock chunk), and `MrxVrSupport` adds the designator getter with the swim rule.

## OPEN

- The `0x800` branch and `FUN_004fa000`; whether gameplay RT also reaches the on-foot controller while the menu has focus (no blocking found).
- When `bSuspendInput` clears for a hidden menu (the animation-complete callbacks).
