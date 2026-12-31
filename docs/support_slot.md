# The support slot: call-ins from the body

A [body slot](body_slots.md) for the player's supports: stockpiled airstrikes, supply and vehicle drops, the helicopter pickup, and mission supports. The slot shows the object the selected support would put into the hand (its designator). Grabbing it calls the support up synchronously: the hand immediately holds the real designator, used like the stock one — thrown (smoke, beacon), fired (flare gun), or held on the target (laser). Game side: [support_menu.md](reverse_engineering/support_menu.md) (the list, Trigger, rules vs widget), [designators.md](reverse_engineering/designators.md) (activation, the five types, completion, cancel), [support_items.md](reverse_engineering/support_items.md).

## Architecture & split

- **Shared support rules (`MrxVrSupport`):** `CanTrigger(oSupport, bShootingGalleryMode)` (returning `nil` or a reason string: `fuel`, `cash`, `zero`, `disabled`, or the support's denial condition) and `TriggerItem(oSupport, bPull)` live in `assets/scripts/MrxVrSupport.lua` and are called by both the stock HUD menu (`MrxGuiHudSupportMenu`) and the VR support slot.
- **The stock menu widget (`MrxGuiHudSupportMenu`):** stays flat play's UI and remains the owner of the player's equipped support list (`CustomData.tItemList`). It imports `MrxVrSupport`, delegates its trigger checks and commencement to `MrxVrSupport.CanTrigger` / `MrxVrSupport.TriggerItem`, and notifies `MrxVrSupport` on initialization (`Attach`), list mutations (`_AddItemToInternalList`, `RemoveItem`, `RemoveAll`), and shooting-gallery toggles (`SetShootingGalleryMode`).
- **The VR front end (`vr/support_slot`):** owns the VR selection, cycling, display prop, and hand interaction. In VR, grabbing the slot confirms and activates the selected support at once (`bPull = false`), so the hand's own trigger operates the designator rather than stock's immediate trigger pull.

## The script side

- **`MrxGuiHudSupportMenu`** (`assets/scripts/MrxGuiHudSupportMenu.lua`, [mod_scripts.md](mod_scripts.md)): imports `MrxVrSupport`; `Trigger` and `TriggerItem` delegate directly to `MrxVrSupport.CanTrigger` and `MrxVrSupport.TriggerItem(oSupport, true)`.
- **`MrxVrSupport`** (`assets/scripts/MrxVrSupport.lua`): pure data and rules, no widget UI calls.
  - **`Refresh`**: reads the player's `Support Menu` list read-only (`MrxGuiBase.GetWidgetByNameAndOwner('Support Menu', Player.GetLocalPlayer())`) and publishes a Lua array of `{name, icon, designator, reason}` tables to `Vr.SetSupportList(tEntries)`. `designator` is the template name activation would equip (`GetDesignator().sDesignationType`, with `MrxSupportTransit`'s swimming → `Flare Designator` rule in `DesignatorOf` so `MrxSupportTransit` does not need a full transcription).
  - **Cadence**: triggered on `Attach` and `OnMenuChanged` (coalesced onto a zero-length `Event.TimerRelative`), plus every 0.5 s while `Vr.IsActive()` (matching `_UpdateStatusDisplay`'s idle cadence) for reasons that change without a list edit (fuel, cash, stock, AA level, recruit cooldown). Previous chains stop via `_nChain`.
  - **`Activate(nIndex, nHand)`**: runs `CanTrigger`, then `TriggerItem(oSupport, false)`. `false` reports `refused` (e.g. recruit busy); a non-nil guid plays `ui_HUD_Support_Select`; `nil` is ambiguous (both a refused equip and `MrxSupportTransit.Commence`, which discards `MrxSupport.Commence`'s return value). Reports status synchronously through `Vr.SupportActivated(nHand, bOk, sReason)`, and `support_slot` checks its hand record immediately after `call_module` returns to decide authoritatively whether a designator entered the hand. Nothing is paid until designation completes ([designators.md](reverse_engineering/designators.md#completion)).
  - Both `Refresh` and `Activate` wrap their bodies in `pcall` and log script errors via `Vr.Log` (`script: MrxVrSupport.<fn>: <error>`).

## Engine → script calls

`script_api::call_module` ([mod_scripts.md](mod_scripts.md)) calls `Script_CallModuleFunction` ([script_calls.md](reverse_engineering/script_calls.md)) synchronously (`bDeferrable = 0`) from `Player_FrameUpdate`, resetting the call state stack first (`lua_settop(L, 0)`, matching engine callers via `Script_PrepareCallState` / `Script_ResetCallStack`). Because activation is synchronous:
- `weapons::expect_temporary(human, hand)` is scoped strictly around the `Activate` call;
- the designator is equipped and in the hand before `activate()` / `press()` returns, with no cross-frame waiting state.

## Assets & display prop

- **Hardpoint:** `HP_VR_Support` in `assets/rigs/player_gear.toml` ([body_slots.md](body_slots.md#the-slot)), under `Bone_Hips`, front right.
- **Generic display template:** `assets/templates/support_slot/MC2VR Slot Display.toml` (`8000F00E`, `ModelName` only). No per-designator shadow templates and no custom VR component are needed:
  - `support_slot` resolves each designator template by name hash (`Template_FindByNameHash`, as `Airstrike.EquipDesignator` does) and reads its stock model hash directly via `Object_GetModelHash(des_tmpl)` (`g_Rel_ObjectModel`). `Satellite Designator` overrides `[ModelName]` to `mc2vr_pda` ([satellite_designator.md](satellite_designator.md)).
  - Spawning the display follows the `LuaJunk_SpawnWithModel` recipe: `World_SpawnObject` on `MC2VR Slot Display`, `SceneObject +0x1a |= kSceneObjectDynamic`, then `Relation_Set(g_Rel_ObjectModel, handle, 0, 0, &model_hash)` before linking to `HP_VR_Support` or the holding palm. Stock designator modules (`MrxSupportDesignatorSmoke` / `Flare` / `Laser`) preload their models at world `Init` via `Pg.LoadAsset`.

## The provider (`vr/support_slot`)

Provider `support`, on foot only.
- **Available** while the engine lets the support menu's opener reach controls (`interaction::kActionSupport`, [interaction_stage.md](interaction_stage.md#gating)), the inventory isn't locked (inv flags `8`), and the list has entries. On world reload (`script_api::on_lua_state_ready`), `support_slot::on_world_reset()` clears stale list and display state.
- **Offered** only while a temporary weapon can be equipped (`reimpl::Inventory_CanEquipTemporaryWeapon`: unlocked, no non-reloading busy weapon, no pending switch/equip action, none of the three excluded action-graph states).
- **Selection:** index into the published list plus entry name; follows the name across list edits, else clamps, and skips entries with no display model.
- **Grab:** holds the support item and calls `MrxVrSupport.Activate` synchronously. On success, the reimplemented `Inventory_EquipWeapon` places the designator in that palm (displacing only that hand's gun, unhiding it, and writing the [hand record](weapons.md#the-hand-record) with source `kSupport`); the display prop is removed and the hand immediately holds `kDesignator`. On refusal (list-level refusal, placeholder, or `Activate` refusal), the hand holds `kDisplayHold` with the entry's name and reason. Activation refusals are kept separate from `g_list[sel].reason` so periodic refreshes cannot overwrite them and re-trigger activation; if a list-level refusal later clears on refresh, activation is attempted once.
- **Prompts & in-world HUD:** hovering an empty hand over the belt slot (`kSlot`) shows `"Grab <name>"` (appending `" (<reason>)"` when refused; keyed on a 32-bit FNV-1a hash of `(name, effective_refusal)` so any name or refusal change re-sends the HUD text, [interaction_prompts.md](interaction_prompts.md#what-a-prompt-says)). While held (and not cooking a live projectile), no status-text label is shown; instead `sync_hud` calls `MrxGuiHudSupportMenu.SyncVr(visible, sel, scroll_dir, vr_reason)` ([mod_scripts.md](mod_scripts.md)) on state changes to drive `Support Menu VR` (carousel with uniform squish-collapse transitions + `VR Resources` Cash & Fuel bar) on the compositor-drawn `support` hand panel ([hand_panels.md](hand_panels.md)).
- **Use:** dispatched by `hand_use::use` ([body_slots.md](body_slots.md#use)):
  - thrown (smoke, beacon): press pulls the projectile into the palm and hides the designator weapon instance so the two do not overlap visually; release throws it (`Weapon_FireShot`'s thrown branch removes the temporary weapon via `Inventory_RemoveTemporaryWeapon(1)`, and `reimpl::Inventory_DrawWeapon` re-elects any gun held in the other hand into `inv +0`);
  - gun (flare, laser): `weapons::hand_trigger` and `weapons::barrel_aim` / `aim_ray`; laser held 1 s on target completes via its stored callback and removes the designator;
  - trigger (satellite): fires `BeginSatelliteDesignation` to start the live overhead feed on the held tablet; left stick pans, holding-hand Use drives the timing minigame, and grip release cancels cleanly ([satellite_designator.md](satellite_designator.md)).
- **Cycle (holding hand's use button):** refused while a projectile is live or satellite targeting is active. Otherwise removes the current designator instantaneously (`hand_use::remove_designator` → `reimpl::Inventory_OnHolsterDone`), advances to the next displayable entry, and activates it synchronously into the same hand.
- **Release (grip):** `hand_use::release` drops a live projectile (it still designates where it lands), cancels an active satellite targeting session (`satellite_designator::request_cancel`), or cancels an unused designator instantaneously (`Inventory_OnHolsterDone`, free; the entry stays in the menu). The display returns to `HP_VR_Support`. Same cleanup when hands become inactive or leave on-foot.
- **Cancel semantics:** `Inventory_OnHolsterDone(human, designator)` calls `Inventory_Unequip` (destroying the temporary link immediately via `FUN_00528210`, with no stow animation and no next-primary check), respects `weapons::other_hand_busy`, and re-elects `weapons::other_hand_gun` into `inv +0`. Stock callers that go through `Inventory_SwitchPrimary` (`LuaAirstrike_RemoveDesignator` on laser completion) also short-circuit to `Inventory_OnHolsterDone` for the VR player. `MrxSupportManager.CurrentlyEquippedSupport[character]` is left overwritten on the next `Commence` as in stock (`CompleteDesignation` compares against its own support).

## Logs

- List changes: `support: list of N: 1 "<name>" (<designator>, <reason>); …`; `support: ERROR designator "<name>" …`.
- State changes: `support: available | <why not> [(no designator equip now: …)] | selection I of N "<name>" (designator "…", refused "…") | support item … | designator D …`.
- Actions: `support: <hand> hand took the support item: …`; `support: <hand> hand activated …: commenced | refused: <reason> (script: …)`; `support: the <hand> hand holds designator D …` (external equips); `support: <hand> hand cycles to …`; `support: next refused: a projectile is live`; `support: the <hand> hand's designator is gone …`; `support: <hand> hand let go of the support item`.
- Removal & display: `hand_use: designator D removed (<why>): Inventory_OnHolsterDone ran | REFUSED …; inv +0 now …`; `support: display H (model M) for <name> … on HP_VR_Support | the holding palm`; `support: display H … removed (<why>)`.
- Script calls: `script_api: MrxVrSupport.Activate(I, H) ran | NOT CALLED …`, `script_api: Vr.SupportActivated(H, 0|1, "<reason>")`.

## OPEN

- Live coverage not yet exercised: flare gun and laser designators (beam + 1 s completion + `LuaAirstrike_RemoveDesignator`), cancelling/cycling with zero primary guns carried or while firing a gun in the other hand.
- Instant supports with no designator (`MrxSupport.Commence` no-designator path): currently skipped by the slot; needs a non-instant-fire grab/confirm UX if any mission support uses it.
- Satellite designator: implemented via `vr/satellite_designator` + `vr/satellite_feed` ([satellite_designator.md](satellite_designator.md)); awaiting live verification.
- In-world support list UI (`MrxGuiHudSupportMenu.SyncVr` / `Support Menu VR` with uniform squish-collapse fix and `VR Resources` Cash & Fuel bar on the `support` hand panel, [hand_panels.md](hand_panels.md)): awaiting live verification; hip-slot and hand-grip pose tuning for designators.
- On-foot controller gates for the support menu opener (human state `+0x3c & 0x200` and its six excluded action states) are not duplicated; `Inventory_CanEquipTemporaryWeapon` covers the equip's own gates.
