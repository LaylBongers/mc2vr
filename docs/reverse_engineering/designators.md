# Designators: activation, the five types, completion

What happens after the support menu fires an entry ([support_menu.md](support_menu.md)): the support's designator is put into the player's hand, used, and its designation calls the support in. Sources: `mrxsupport*` / `mrxsupportdesignator*` / `mrxsupportmanager` scripts, the `world` TDB (`tools/tdb_dump.py`), and Ghidra plates (`LuaAirstrike_EquipDesignator`, `Inventory_EquipTemporaryWeapon`, `WeaponLaser_UpdatePose`, `Template_IsDesignator`). The designator as an inventory item: [support_items.md](support_items.md); throws: [explosives.md](explosives.md).

## Support modules

- Every support is a Lua module inheriting `MrxSupport` (fuel / cash cost, recruit, delivery vehicle, VO) with an `oDesignator`, an instance of one of five designator modules inheriting `MrxSupportDesignator`. `oDesignator:GetType()` names it.
- Which designator (the module's `Create`):

  | type | module | supports |
  |---|---|---|
  | `smoke` | `MrxSupportDesignatorSmoke` | supply / vehicle drops (`mrxsupportdelivery`, `mrxcratedelivery`, blue smoke), heli deliveries, the helicopter pickup (`mrxsupporttransit`, blue), bombing run, cluster bomb, MOAB, daisy cutter, gunship, tank buster, CAP, most mission freebies |
  | `beacon` | `…Beacon` | artillery, cruise missile, HARM, smart bomb, strategic missile |
  | `flare` | `…Flare` | boat delivery; the helicopter pickup while swimming |
  | `laser` | `…Laser` | bunker buster, laser-guided bomb, fuel-air bomb |
  | `satellite` | `…Satellite` | carpet bomb, rocket artillery, surgical strike, satellite-guided / cluster bombs |

## Activation

1. `TriggerItem` → `oSupport:Create(owner)`, `:Commence(bFireImmediately = true)`.
2. `MrxSupport.Commence`: without a designator the support starts at once (`BeginSupportSequence`). Otherwise: recruit available, `oDesignator:SetOwner`, completion callback = `BeginSupportSequence`, **`MrxSupportManager.CurrentlyEquippedSupport[character] = support`** (one per player, replaced by the next), `oDesignator:Commence(bFireImmediately)`.
3. `MrxSupportDesignator.Commence`: `Airstrike.EquipDesignator(owner, sDesignationType, nil, nil, bFireImmediately)`, then reserve 1; returns the weapon guid (nil if the equip was refused), the laser and satellite modules `EquipDesignator`'s result (a tail call). So `MrxSupport.Commence` returns the guid, `false` (no recruit, a malformed designator) or `true` (no designator). `MrxSupportTransit.Commence` (the heli pickup) calls `MrxSupport.Commence` and discards its result: it returns nothing either way, so stock `Trigger` (`if not bSuccess`) skips the cue and the flying icon for it. The laser and satellite modules pass a callback instead of the nils (`LaserFinished` / `BeginSatelliteDesignation`, args `{self}`); the laser always passes `false` for the pull.
4. `LuaAirstrike_EquipDesignator(human, templateName, fCallback, tArgs, bPull)`: the template by name (`sDesignationType` is the template's name), `Inventory_EquipTemporaryWeapon(template, callback pair, bKeep 0, bPull)`: a temporary primary in the hand (link flag 2, inv `+0`; the held gun holstered), the callback stored as a component on the weapon. **`bPull` pulls the trigger at once**: the menu's own RT press continues as the designator's trigger (a thrown one is thrown on its release; the flare gun fires).

## Completion

- **Thrown and flare: the projectile's ObjectScript.** `Smoke Grenade Projectile`, `ammo_designator_beacon` and `Flare Projectile` carry ObjectScript `C99A2DDE` = **`MrxSupportManager`** (hash of the name). Its object callbacks:
  - `OnActivate(designator, player)` (on spawn, deferred to the object's wake): `SupportQueue:Add(player, CurrentlyEquippedSupport[player], designator)`;
  - `OnDesignate(designator, player, target, bSuccess)` (and `OnDeactivate`, which forwards): still attached to the player → `Airstrike.RemoveDesignator`; else the queued support; flare-like (`bDesignateOnDeath`) needs the death; once only (`bDesignated`); position → `SetDesignationParameters`; AA level too high → `RefillDesignator` + `OnDeny` + message; then the validation queue (`ValidateGroundDropZone` / `ValidateWaterDropZone`: `Ai.TestDropZone`) or `CompleteDesignation`. The beacon sticks: a contact handler (`FUN_00524f10`, string `OnDesignate`) presumably raises it on impact. Which event raises it for the smoke grenade (landing, settle): not traced.
  - Flare: completion spawns `Flare Projectile Stage 2` at the flare (`Airstrike.SpawnOrdnance`).
- **Laser: hold for 1 s.** SpecialCaseType 3 puts the weapon in `Weapon_UpdateFire`'s laser mode (`WeaponLaser_UpdateState` shows the beam while the trigger is held, `WeaponLaser_UpdatePose` poses it from the fire slot and accumulates time). At 1.0 s the stored callback runs: `LaserFinished(self, uGuid)`: AA, fuel and recruit checks, designation at `Object.GetPosition(uGuid)`, `CompleteDesignation`, recruit cooldown.
- **Satellite: a view, not a throw.** Firing the trigger item runs `BeginSatelliteDesignation`: `MrxSound.EnterSatelliteView`, `Player.SetPDAMapMode` (the PDA [player mode](player_modes.md)) with `MrxGuiManager.ToggleSatellite('pmc')`, the satellite minigame data / cost / success callback. `SatelliteTargettingEnd` (target picked) → `SetTargetLocation`, completion after a timer; `SatelliteTargettingCancel` leaves the view.
- **`MrxSupportManager.CompleteDesignation`**: if this is the player's current support → cleared and `Airstrike.RemoveDesignator(player)` (a laser or satellite still in the hand goes); recruit / fuel denials → `OnDeny`; then the designator's callbacks → `MrxSupport.BeginSupportSequence`: **the cost is paid here** (fuel; a freebie, else cash or one stockpile count), `Net.SendEvent_Support`, event `SupportUsed`, the module's `DesignationCallback` (the plane, drop or helicopter).

## Cancel

- No script cancel: switching away from the designator (any `Inventory_SwitchPrimary`: RB, D-pad right) destroys the temporary link ([weapon_inventory.md](weapon_inventory.md)); since the cost is paid only on completion, an unused designator costs nothing and the entry stays in the menu.
- What the switch leaves of `Commence`: `CurrentlyEquippedSupport:AddSupport(support)` is a plain `CurrentlyEquippedSupport[Player.GetCharacter(owner)] = support`, overwritten by the next `Commence`; it's read by a designator projectile's `OnActivate` (none after a cancel) and by `CompleteDesignation`, which compares it with its own support. The recruit is only checked (`IsRecruitAvailable`; the cooldown starts on completion), `SetReserveAmmo 1` and the laser / satellite callback are on the destroyed weapon. So the switch is a complete cancel; stock leaves the stale assignment too.
- `Airstrike.RemoveDesignator(player)` (`LuaAirstrike_RemoveDesignator` → `Inventory_SwitchPrimary`): from `OnDesignate` and `CompleteDesignation`.
- A thrown designator, once released, is removed by the throw ([explosives.md](explosives.md)); a later deny refills it (`RefillDesignator`).

## Templates

| template | id | class | model asset (script `Pg.LoadAsset`) | use | EquipmentDock RemoteHardpoint |
|---|---|---|---|---|---|
| Smoke Designator | `800052F2` | WeaponThrown | `global_weapon_m34wp` | throw: `Smoke Grenade Projectile`, 12 m/s at every pitch, ThrowAngle 30°, GravityScale 1, no cook | `38469E35` |
| Beacon Designator | `800063E7` | WeaponThrown | — | throw: `ammo_designator_beacon` (sticky), same speeds, GravityScale 2 | `38469E35` |
| Flare Designator | `80007CCC` | gun (FireType 1, SpecialCaseType 2, clip 1) | `global_weapon_sw500` | fire: `Flare Projectile` (GravityScale 0.4) | `BF4AAD1B` |
| Laser Designator | `80007CCE` | gun (FireType 0, SpecialCaseType 3 laser, clip 999) | `global_weapon_laserrangefinder` | hold the trigger on the target 1 s | `BF4AAD1B` |
| Satellite Designator | `800052F3` | WeaponTrigger (TriggerName `0629F240`) | — | fire → satellite view | `38469E35` |

- All Equipment TYPE 0; the flare and laser are class `Pistol` with EquipRemote = the right palm helper `F450ED0D`, offhand the left `FA761573` ([skeleton.md](skeleton.md)); the others have no Equip hardpoints. Every dock row: priority 0, LocalHardpoint `E03385F6` (the weapons' side hardpoint), the same stow / equip actions. The RemoteHardpoint names aren't recovered; neither `38469E35` nor `BF4AAD1B` is on a player model ([hardpoints.md](hardpoints.md)).
- `MrxSupportDesignatorSmoke`, `MrxSupportDesignatorFlare`, and `MrxSupportDesignatorLaser` call `Pg.LoadAsset(<model>, "model")` in `Init` (and `UnloadAsset` in `Deinit`), keeping those designator models resident in gameplay.

## OPEN

- The event that raises `OnDesignate` for a landed smoke grenade; where the laser callback's `uGuid` comes from (`[0x01174f30]+0x18` is the script system's `lua_State`, not an object: [script_calls.md](script_calls.md#the-state)).
- Whether the laser timer resets when the beam goes off (`WeaponLaser_UpdateState`).
