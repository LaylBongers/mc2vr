# Weapons in VR (OPEN — design, VR slots built)

Held weapons become VR-interactable: grabbed by the tracked hand, fired along the barrel, stowed in two VR slots reached over the shoulders. Game side:
- [weapon_inventory.md](reverse_engineering/weapon_inventory.md): ownership, vanilla pickup, ammo;
- [weapon_attachment.md](reverse_engineering/weapon_attachment.md): pose, hardpoints, physics;
- [weapon_fire.md](reverse_engineering/weapon_fire.md): trigger to projectile;
- [pad_input.md](reverse_engineering/pad_input.md): logical buttons.

Body and hands: [full_body.md](full_body.md). Controllers: [input_injection.md](input_injection.md).

## Target design

- **Two VR slots.** Reach over the right shoulder for slot 1 and the left for slot 2 (Boneworks-style), grip to draw. Any gun fits any slot: every Equipment type 0 weapon (rifles, RPGs, SMGs: the engine's "primary" is every gun). Explosives (type 1, their own button) and temporary weapons (link flag 2, the airstrike designator) keep the stock handling.
- **Stowed guns are invisible** (decided 2026-12-22): a slotted gun is owned, not in hand, hidden, exactly the engine's no-holster state. Hanging them visibly would need hardpoint tooling for two slots that fit every gun; in first person they're out of view anyway. A third gun with no free slot stays in that same state, unreachable but kept.
- **The VR player is the local player's character** (player 0's `+0x20`), always: the engine-side slot behaviour has no HMD or tracking condition and no vanilla fallback. The hand interactions need the tracked hand, so without a headset the slots simply can't be reached (the no-HMD mode becomes HMD emulation later).
- **Only the player draws.** The engine never puts a VR slot gun into the hand by itself (loads, gives, scripts, the picker); the player draws it.
- **Grab, not pick up.** Grabbing a ground weapon at its grab point holds that same object in the hand and makes it usable at once. It doesn't join the inventory until it's stowed. The vanilla "pick up" (straight into the inventory, or add ammo) has no VR equivalent at grab time.
- **Drop is permanent.** A weapon you let go of falls to the ground. To keep it, stow it. A drawn weapon leaves its slot empty until it's stowed again. **Automatic returns go home** (decided 2026-12-22): a drawn gun remembers the slot it came from; whenever the game puts it away for you (a scene, a save, a script), it returns only to that slot, and drops if something else was stowed there meanwhile. A gun from the ground takes the first free slot. Predictable with two hands: each gun has its own slot, whatever the order.
- **Same-type stow adds ammo.** Stowing into either slot when either slot holds the same type (same AmmoTemplate) adds ammo to the carried weapon and consumes the stowed one.
- **Intent prompt** shows what releasing at the shoulder will do: stow, or add ammo. It reuses the game's context-action prompt ([Intent prompt](#intent-prompt)).
- **No gun in hand through a scene** (decided 2026-12-22): when a cutscene or scene transition starts, the gun in hand returns to its slot by the return rule, else it's dropped ([Scenes](#scenes)).
- **Two hands** (planned): two-handed grip, a single gun in the left hand, akimbo ([Two hands](#two-hands-planned-open)).

## Engine mapping (plan, from the static RE)

Everything goes through the game's own operations. Vanilla's two-weapon cap exists only in `Human_PickupWeapon`, which VR doesn't call, so three owned primaries (hand plus two slots) are allowed.

- **Held** = owned plus equipped: `Inventory_AddWeapon` + `Inventory_EquipWeapon`. The player controller fires, aims and reloads RuntimeInventory `+0`. `Weapon_UpdateFire`'s owner-inventory gate needs weapon == inv `+0`, and the HUD and max reserve read the owner. So a held weapon needs this state.
  - **On the grabbed object itself, no clone** (decided 2026-12-22). Vanilla re-links the ground object itself for non-ordinary handles, so this is an engine path. The inventory stores the stowed weapons; a drawn weapon is simply held until it's stowed again. New object types aren't needed so far.
- **In a slot** = in the gun's own EquipmentLink record, so every engine removal (the HQ strip, `DestroyAllWeapons`, a detach, death) empties the slot by itself and loads see it: owned, link flag 1 clear, `+4` = 0 (no holster), and the slot in the record's padding: `+9` = 1 / 2, `+0xa` = u16 `0x5652` ('VR'). The physical state is the stock no-slot attach: hidden bit set, a `RuntimePhysicalLink` with parent 0 and the identity pose.
  - **Why `+4` = 0 and the padding:** `+4` ≠ 0 would put the gun under the engine's visibility pass, which runs every frame on foot and shows / hides every link with `+4` ≠ 0 (a synthetic slot hash would be un-hidden by the HQ's enable-weapons mode 0); links with `+4` = 0 are left alone. The padding is never initialised or read by the engine (proof: [weapon_inventory.md](reverse_engineering/weapon_inventory.md#equipmentlink-padding-static-2026-12-22)); the magic keeps garbage there (one record copy rebuilds the record from stack) from reading as a slot.
  - **Save / load:** link records aren't saved; the slot survives as the gun's position in the saved weapon list ([OPEN](#open), Saves).
- **Return-to-slot rule** (user decision 2026-12-22, `weapons::return_slots`): the slot record stays on the link while the gun is held — the **"taken from" tag** (a draw doesn't clear it; a drop deletes the link record and the tag with it). Every automatic return of a gun to a slot (the placement, a [scene](#scenes) start, the save list) follows one rule:
  - **tagged:** only its own slot, if free; if something was stowed there meanwhile, it never takes the other slot: no slot (placement), dropped (scene), left out (save);
  - **untagged** (grabbed from the ground, given by the loadout): the first free slot (1, then 2), else the same no-slot outcome.
  - The function takes the guns returned together (two hands, planned): tagged guns are served first, so an untagged gun never takes a slot another gun of the batch owns by tag, and each held gun returns to its own slot whatever the order. An **explicit stow** into a zone names the zone's slot (overriding the tag) before the placement runs.
  - Logs name the rule: `own slot N`, `own slot N taken`, `first free N`, `no free slot`.
  - Risk: the record copy `FUN_00672fc0` rebuilds the padding from stack ([weapon_inventory.md](reverse_engineering/weapon_inventory.md#equipmentlink-padding-static-2026-12-22)); if it ever hits a held gun, the magic fails and the gun reads untagged (first free). Not seen.
- **Placement** = the reimplemented `Inventory_AttachToHardpoint` (holster branch) and `Inventory_AttachToHolster`: a VR slot gun being holstered gets its slot by the return rule (record cleared on no slot); then the stock no-slot attach (`weapons::place_in_slot`). Every engine path into a slot (stows, gives, loads, `Inventory_EquipWeapon` holstering instead, scripted unequips) goes through it.
- **Stow** = name the slot in the held gun's link, then the engine's instant unequip, `Inventory_OnHolsterDone(h, weapon)` → `Inventory_Unequip` (link flag 1 cleared, inv `+0` = 0, inv `+0xc` = weapon, event `0xd8db0afe`) → `Inventory_AttachToHardpoint(bHolsterFree)` → the placement puts it in that slot.
- **Draw** = `Inventory_EquipWeaponByPlayer` on the slotted gun (the stock equip: it re-links it to the hand hardpoint). The engine's per-frame visibility pass then shows it (its `+4` is the hand's). Never the picker paths (`Inventory_SwitchPrimary`, `Inventory_HolsterPrimary`, `Inventory_DrawPending`): those play the stow animation, set inv flag 4 (which blocks firing) and pick an arbitrary gun.
- **Only the player draws:** the reimplemented draw primitives decide it ([reimpl.md](reimpl.md)). Game code's `Inventory_EquipWeapon` of a VR slot gun not in hand (the pickup commit) holsters it instead, while a link flagged in hand (`EquipmentLink_OnLoaded` restoring the held gun after a load or a hibernation wake) goes back into the hand: restoring, not drawing; `Inventory_DrawWeapon` (Lua EnableWeapons, the instant temporary removal) and `Inventory_DrawPending` (after an animated holster, the picker, Lua EquipWeapon) don't draw for the VR player and clear its pending-draw / switching flags (2, 4); `Inventory_SetPrimaryInstant` (the give's in-hand gun) does nothing for it.
- **Release** = `Inventory_DropWeapon`, then our impulse from the controller's velocity (actor vt `+0x90`) in place of the stock (0, 2, 0).
- **Same-type stow** = `Weapon_AddAmmo(carried, stowed reserve + its clip as magazines)` (the reserve counts magazines; AddAmmo caps at the max including upgrades), then `Inventory_DetachWeapon` and `Object_DestroyPickup` on the stowed object (decided 2026-12-22: the real ammo, not vanilla's fixed AmmoValue). The clip counts as a magazine only when full (clip == max clip); a partial clip is dropped (decided 2026-12-22: no sorting half-empty mags, matching vanilla discarding leftover rounds on reload).
- **Ground weapon ammo:** a weapon carries what vanilla would give on a "take" pickup (decided 2026-12-22). Vanilla's take copies the ground object's own clip and reserve, and `Inventory_DropWeapon` sets an AI dropper's reserve to a fraction of max. So enemy drops need no change: the stock drop already fills in the ammo.
- **Pose in hand:** the engine puts the weapon's origin (its grip; weapons have no grip hardpoint) on the hand hardpoint, **bone 83**, the right palm helper under `Bone_RHand`. That bone is inside the subtree our pose writer drives, so the weapon follows the tracked hand through the engine's own attachment. Muzzle, firing and rendering agree within the frame.
  - One addition: the player's root isn't queued for the attachment pass every frame (only when its pose changes, live), so we queue it each frame (`AttachSys_QueueRoot`) unless a run shows the weapon follows anyway.
  - The off-hand grip hardpoint is bone 61, the left palm helper.
- **Fire:**
  - **Trigger:** the RT byte at the pad-state layer. The controller does pull/release, auto-reload and dry fire as stock.
  - **Reimplement `Weapon_UpdateFire`** (plaintext, `__stdcall(rw, weapon, dt)`, one call site `0x0051d0e9`). For the VR player's held weapon:
    - direction = the barrel (muzzle forward), computed at fire time from this frame's muzzle;
    - no stance-2 requirement and no aim-ready (`0x20`) requirement, so it fires on the trigger with no stance-raise blend;
    - everything else stock: refire, `Weapon_CanFireNow`, the owner-inventory gate, scatter, `Weapon_FireShot` → `Weapon_Fire`.
    
    With the direction on the barrel, the `MaxAimAngle` gate and clamp are no-ops.
  - **Aim ray:** reimplement `Player_UpdateAimRay` (call site `0x006a09f6`, after the controller) with the muzzle and barrel as the ray. It feeds the shot range (`Projectile_InitFromSpawn`), the reticle and target collection. One frame late is acceptable there.
  - Keep human-state `+0x28/+0x2c` at 0 (they replace the direction).
- **Scatter:** reimplement `Weapon_UpdateScatter` to use the aim-mode range for the VR player. Don't inject LT, which brings the aim camera and animation.
- **Reload:** a VR gesture or button → the X byte, or `Weapon_Reload` directly.
- **Suppressed in VR:**
  - The weapon picker (the VR player): the reimplemented `Inventory_SwitchPrimary` refuses, except while a temporary weapon is in hand (the designator's removal goes through it; the re-draw after is refused by `Inventory_DrawPending`). It's the one function behind every switch (RB 0x15, D-pad right 4, character command 8, Lua, the airstrike designator's removal, network), so the decision is refused where it's made. Unbinding RB / D-pad right at the pad layer was rejected: it would also take them from any other use (the PDA and other PlayerModes read the same pad; not surveyed), and the other callers would still switch.
  - The Y pickup prompt and press (the player whose hands follow the controllers): the reimplemented `Player_SetContextAction` drops ids 2/3. The press reads player `+0x88`/`+0x8c`, so both go.

## Built

- **`Weapon_UpdateFire` reimplemented** (2026-12-22, [reimpl.md](reimpl.md)) with the barrel aim for the weapon of the character whose hands follow the controllers (`vr/weapons.cpp`, `full_body::tracked_character`). Not live-verified yet. Live (2026-12-22): shots leave the gun in the hand along its aim; trigger → first shot 1 frame (stock 7). A later window averaged 9 (max 34) with the body posed throughout: presses during reloads, when the gun can't fire (confirmed by play).
- **The controller trigger fires** (2026-12-22, live-verified): right trigger → RT through the pad layer ([input_injection.md](input_injection.md)). Trigger → first shot 1 frame in every window; an empty gun dry-fires (clicks) as stock. The controller still raises the stance and calls `Weapon_PullTrigger` from the second held frame.

- **Grab and drop, right hand** (2026-12-22, live-verified: 7 drop/grab cycles of the same object with firing between, the empty hand stays empty and doesn't fire, no auto-draw after a drop; presses that found nothing in reach had the nearest gun at 0.31–0.43 m, so the reach wants tuning for comfort; `vr/weapons.cpp`, `hooks/weapons.cpp`):
  - **Hold to grip:** the grip action (`tracking::grip`) with hysteresis, closing above 0.6 and opening below 0.35. On Index it's the squeeze (the hand closing on the controller).
  - **Grab:** pressing grip with an empty hand takes the nearest unowned primary gun from the player's nearby-pickup list (player `+0x468`/`+0x46c`) whose origin (its grip) is within 15 cm of its hand hardpoint. The grab runs `SceneObject_ClearDynamicFlagTree`, then `Inventory_AddWeapon` + `Inventory_EquipWeapon` on the object itself.
  - **Drop:** releasing grip while holding (outside a slot zone, below) calls `Inventory_DropWeapon` (the stock (0, 2, 0) impulse for now; a throw needs the mass).
  - **Starting guns:** in the VR slots, the hand starts empty (below).
  - **Attachment queue:** the tracked character is queued every frame (`AttachSys_QueueRoot`, at the `CameraTable_FillLoop` call site).
  - 10 s log: `weapons: grip presses releases | grabs drops nothing in reach (nearest beyond reach) | attachment queued frames`; each grab and drop is logged.

- **VR slots in engine state** (2026-12-22, not live-verified; `vr/weapons.cpp`, `reimpl/weapons/inventory_holster.cpp`, `inventory_draw.cpp`). Replaced the first pass (2026-12-22, live: stow and draw worked, the chest-bone link parent held), which kept its own slot table, hung the guns visibly from `Bone_Chest`, stowed the starting guns after a settle wait and undid stock hand changes after the fact. The user's verdict: that hot-patched the engine's results; the decisions now live in the functions that own them.
  - **Zones, one test for stow and draw, from the real hand:** the tracked right controller (grip pose) relative to the tracked HMD, in the head's yaw frame (its twist about +Y; STAGE, real metres, so the playspace scale doesn't enter). In a zone: no lower than `kZoneBelowEyes` 0.30 m under the HMD (≈ shoulder height), at least `kZoneBehindEyes` 0 m behind the eyes' plane, within `kZoneReach` 0.85 m of the HMD; the side of the head's centre line picks slot 1 (right) or 2 (left). The poses are the ones the body was last posed from (`full_body::stage_frame`, the previous update).
  - **Release while holding,** hand in a zone: a same-type gun (WPB `+8` AmmoTemplate) in either slot (the zone's first) → **ammo add**: `Inventory_DetachWeapon`, `Weapon_AddAmmo(slotted, reserve + (clip == max clip))`, `Object_DestroyPickup`. Else the zone's slot empty → **stow** (above). Else, or outside a zone → drop.
  - **Press with an empty hand** in a zone whose slot holds a gun → **draw** (priority over ground guns).
  - **Slot contents** (zones, prompts, the log): the human's EquipmentLink records walked like `LuaHuman_GetAllWeapons`, a gun in slot *s* = slot record *s*, `+4` = 0, not in hand.
  - **Starting guns, HQ, loads:** no VR code. A give (`Inventory_GiveWeapon`, the loadout) holsters each gun through the placement (slots 1, 2, then no slot) and its in-hand gun's `Inventory_SetPrimaryInstant` does nothing; Lua DisableWeapons' instant unequip stows the held gun the same way and EnableWeapons' draw doesn't happen; `EquipmentLink_OnLoaded` re-holsters every holstered link through the placement and puts a link flagged in hand back in the hand.
  - Logs: each grip press/release (`weapons: grip press|release (held …): zone … | hand from HMD …`), stow (`stowed …: slot N holds …, hidden …`), draw, ammo add, drop, grab, refusal; each placement (`weapons: holster <gun> -> slot N | no slot 0 (<rule>)`); each game equip turned into a holster; **the inventory on change** (`weapons: inventory of <human>: hand … (link flags … hidden …) | slot 1 … | slot 2 … | unslotted N (…) | visibility mode …, inv flags …`); 10 s: presses, grabs, drops, stows, draws, ammo adds, refusals, placements per slot, game equips holstered, attachment-queue frames; slots, zone frames, prompt frames.
- **Weapon picker refused, vanilla pickup prompt dropped** (2026-12-22, not live-verified): `reimpl/weapons/inventory_switch.cpp`, `reimpl/player/context_action.cpp` ([reimpl.md](reimpl.md)).
- **Intent prompt** (2026-12-22; shown live under id 18, own text not live-verified): below.
- **Scenes** (2026-12-22, not live-verified): below.

## Intent prompt

The game's context-action prompt ([context_action.md](reverse_engineering/context_action.md)) is reused with VR's own text.

- **Owner:** the reimplemented `Player_SetContextAction`. `weapons::on_before_player_update` decides the hand's prompt each frame (before `Player_FrameUpdate`); `weapons::on_context_action` substitutes it for the vanilla offer and writes its text.
- **Prompts:** gun in hand, hand in a zone → same-type slotted gun: **"Take ammo"**; zone's slot empty: **"Stow <gun>"**. Empty hand in a zone whose slot holds a gun: **"Draw <gun>"**. Empty hand within reach of a ground gun: **"Grab <gun>"**. A release that would drop: no prompt.
- **Text:** literal English words around the gun's name tag, e.g. `Stow [0x<display-name hash>]`. The HUD's expander copies text outside brackets verbatim and resolves the name tag ([context_action.md](reverse_engineering/context_action.md#ids-and-text)). Live 2026-12-22 the vanilla tag `PickupWeaponName` read "Equip assault rifle" for a stow, the opposite of what happens. Untranslated; translated strings would need a `StringDb_Lookup` wrap (OPEN).
- **Id 18:** stored and sent under id 18 (StowHVT), which the on-foot Y press ignores, so a gamepad Y can't call `Human_PickupWeapon` on our targets. Live 2026-12-22: the HUD showed text under id 18.
- **Re-send:** the store compares (id, target); a change of the prompt's kind on the same target (an ammo add, then a draw of the gun it went into) re-sends anyway.
- **Precedence:** while up, the hand's prompt replaces any other offer (vehicles, grapple).

## Scenes

No gun stays in hand through a scene: the held VR slot gun goes into a slot by the [return-to-slot rule](#engine-mapping-plan-from-the-static-re) (its own slot if tagged and free, the first free one if untagged) through the normal stow; otherwise (its own slot taken, both slots full, or the stow refused) it's dropped (`Inventory_DropWeapon`). A held trigger is released first (`Weapon_ReleaseTrigger`), since the unequip refuses while the gun is the busy weapon. A temporary weapon in hand (the designator) is left to the engine. `weapons::on_weapons_disabled` / `on_cinematic_mode` → `empty_hand_for_scene` (`vr/weapons.cpp`).

The engine's own scene starts, found statically ([weapon_inventory.md](reverse_engineering/weapon_inventory.md#scene-starts-static-2026-12-22)):
- **Lua `Human.DisableWeapons`** (the HQ, scripted sequences): the reimplemented `LuaHuman_DisableWeapons` empties the VR player's hand before its body's instant unequip, hide-all and lock ([reimpl.md](reimpl.md)). Before, with both slots full, the unequip's placement left the held gun hidden in no slot, unreachable; now it drops. Active.
- **`Player_SetCinematicMode` entering cinematic mode** (the script PlayerMode, its own camera; cutscenes): its two plaintext call sites are MidHooked (`hooks/weapons.cpp`). **Logged only for now** (`kCinematicModeEmptiesHand`): the `script` camera class was seen live for the vehicle-hijack QTE ([camera_classes.md](reverse_engineering/camera_classes.md)), and besides the script PlayerMode one other, unidentified owner builds that camera (`0x0046b530`, no static caller), so whether a hijack enters cinematic mode can't be told statically. Vehicles must not take the gun.
- **Vehicle seats** call neither: entering a car only changes the weapons' visibility (live 2026-12-22: the inventory and its flags don't change).
- While in cinematic mode the hand doesn't draw or grab (presses logged and ignored) and shows no prompt.

Logs: `weapons: Lua DisableWeapons(<human>) (the VR player)`; `weapons: Player_SetCinematicMode(on|off) at Lua|network mirror, player 0|other (character …)[, already in it]`; `weapons: scene start (<trigger>): <rule> -> stowed <gun> into slot N | <rule> -> dropped <gun>[ (stow refused)] | hand empty | <gun> in hand isn't a VR slot gun` (rule: `own slot N`, `own slot N taken`, `first free N`, `no free slot`); `weapons: cinematic mode entered (not acted on yet): hand <gun> would stay empty | stow into slot N | drop (<rule>)`; `weapons: grip press ignored: cinematic mode`; 10 s: `weapons: scene starts: stowed= dropped= | grip presses ignored in cinematic mode=`.

OPEN:
- Live: a cutscene and the vehicle-hijack QTE (does either call `Player_SetCinematicMode` / `DisableWeapons`?); then turn `kCinematicModeEmptiesHand` on if the hijack doesn't enter cinematic mode (else find what tells them apart).
- Other transitions: a save never carries a gun in hand (the held gun is saved into its slot by the return rule or lost, [OPEN](#open), Saves); death/respawn and fast travel weren't traced.

## Two hands (planned, OPEN)

Design from the static RE (2026-12-22), not built. Wanted: (a) a two-handed grip, (b) a single gun in the left hand (left-handed players; the RPG from the left shoulder), (c) akimbo, each trigger firing its own gun, the HUD showing the most recently fired gun. Game side: [weapon_inventory.md](reverse_engineering/weapon_inventory.md#dual-wield-static-2026-12-22), [weapon_fire.md](reverse_engineering/weapon_fire.md#one-busy-weapon-per-inventory), [weapon_attachment.md](reverse_engineering/weapon_attachment.md#a-gun-in-the-left-hand).

**No native dual wield to follow.** `Equipment +0x1c` bDualWield and the Offhand hardpoints (`+0x14`/`+0x18`) are registered by the template descriptor and never read by code; the engine has one in-hand gun (inv `+0`) and one busy weapon (inv `+0x20`). So akimbo extends the engine's model as if its source had grown a second hand, in the functions that own each decision.

### Model

- **Hand of a held gun:** link flag 1 (in hand) for both hands, plus a hand bit in the EquipmentLink padding (`+9` bit 7 = left; the slot number keeps bits 0–1: the slot while holstered, the "taken from" tag while held — `recorded_slot` must then mask the hand bit). Everything that keys on "in hand" by the link flag keeps working: `Inventory_Unequip`, `Inventory_AttachToHardpoint` (no re-holster of an in-hand link), and `EquipmentLink_OnLoaded`, which re-equips links flagged in hand after a load or wake, so both hands survive loads through the reimplemented equip reading the hand bit.
- **inv `+0` = the active gun:** the in-hand gun used last (the trigger pulled last; the only one when one hand holds a gun, whichever hand). Every one-gun reader keeps one coherent answer: the HUD (`FUN_005ee1a0`, `HudWeapons_PollChanged`), the weapon camera params (`FUN_0071c1d0`), the controller. This is the HUD rule the user asked for, with no HUD change.
- **The other hand's gun** = the owned link flagged in hand that isn't inv `+0` (walked from the links, at most a few).

### Changes, by owner

1. **Equip** (`Inventory_EquipWeapon`, ours): a hand parameter for the player's equip. The hand attach takes the hand's hardpoint (right: `Equipment +0x10`, bone 83; left: bone 61, the left palm helper) and a per-hand grip pose; the other hand's gun stays in hand (the stock equip holsters the previous primary: that branch applies only when the same hand already holds a gun). Sets the hand bit; inv `+0` = the new gun.
2. **Visibility** (`Inventory_SetWeaponVisibility`, thunk `0x00529ce0` → relocated native `0x02975000`; callers `WeaponSystem_FrameUpdate` `0x0051da70`, the state change `0x0051c328`, net `0x006fc686`/`0x006fc6a8`): mode 2 hides every type-0 link with `+4` ≠ 0 that isn't inv `+0`, so it would hide the other hand's gun every frame. Reimplement it (from the native) with "in hand" = link flag 1, entered from its plaintext call sites (the body is relocated SecuROM code).
3. **Unequip bookkeeping** (`Inventory_OnHolsterDone` `0x00527750`, plaintext, small): it sets inv `+0` = 0 whatever weapon it unequips, so stowing the other hand's gun would empty the active hand. Reimplement: clear inv `+0` only when it is the weapon unequipped, and make the other hand's gun active then. The VR drop/stow (ours) re-elect the active gun the same way after `Inventory_DropWeapon` / `Inventory_DetachWeapon` (which clear inv `+0` when it's the dropped gun).
4. **Busy weapon** — the core change. `Weapon_PullTrigger` refuses while inv `+0x20` holds *any* weapon, `Weapon_ReleaseTrigger` only clears it for its own weapon, `Weapon_Reload` refuses while it holds another weapon, the reload animation finishes `Weapon_FinishReload(inv +0x20)`, and every inventory operation refuses while a non-reloading busy weapon exists ([weapon_fire.md](reverse_engineering/weapon_fire.md#one-busy-weapon-per-inventory)). Per-gun state already lives on the weapon (RuntimeWeapon `+0x26` bit 0x10 trigger held, `+0x32` bit 1 reloading). Engine-integrated rule: inv `+0x20` means "a busy in-hand weapon, if any"; the per-hand truth is the weapon's own bits.
   - Reimplement `Weapon_PullTrigger` (native `0x024e6a10`, 138 instructions, one VM-gated store lookup at `0x024e6ba3` to resolve live): for the VR player a gun may pull when *it* isn't busy; inv `+0x20` is set only when empty. Reached from our trigger module directly (the thunk `0x0051df70` stays for NPCs, AI and scripts).
   - Reimplement `Weapon_ReleaseTrigger` (`0x0051e0e0`, plaintext): releasing hands inv `+0x20` over to the other in-hand gun if that one is still held or reloading.
   - Reload: `Weapon_Reload(weapon, 1)` (bForce) completes at once (`Weapon_FinishReload`), with no animation dependency, as Lua `Weapon.Reload` can. Engine-integrated alternative: a reimplemented `Weapon_Reload` (native `0x004bc0c0`, `.text`, mutated with gate calls) whose finish is owned by the VR reload gesture (the gesture replaces the reload animation that finishes the stock reload). Cost: the transcription plus a gesture design; until then bForce.
   - `ready()` in our inventory functions keeps refusing while any hand fires (no draw/stow mid-burst). Letting the idle hand stow while the other fires needs `ready()` per weapon in ours and in the reimplemented `Inventory_OnHolsterDone`.
5. **Fire gate** (`Weapon_UpdateFire`, ours): the owner-inventory gate "weapon == inv `+0`" becomes "weapon in hand (link flag 1)" for the VR player; inv `+0x24` and flags `& 6` unchanged. `Weapon_GetMuzzlePose`, the barrel aim and `Weapon_Fire` are per weapon already.
6. **Trigger** — a per-hand trigger module replaces the RT pad byte for the VR player (feeding RT would drive inv `+0` through the controller and fire the wrong gun). Per hand, mirroring the controller's RT block ([weapon_fire.md](reverse_engineering/weapon_fire.md#controller-rt-block-static-2026-12-22)) with the same engine calls: held and `Weapon_CanFire` → make it the active gun, `Weapon_PullTrigger` (at once: the stock first-frame wait is the stance raise, which VR doesn't use); can't fire → `Weapon_CanReload` → reload, else on the press `Weapon_DryFire` (plus the stock dry-fire event `0x4997b44a`); release → `Weapon_ReleaseTrigger(weapon, −1, 0)`. Reload button / gesture per hand. The controller's own RT path then never runs for the VR player (RT byte 0; X likewise if the per-hand reload owns it).
7. **Left hand alone** (b) is the same model with one gun: inv `+0` with the left hand bit. Only the attach (1) and the trigger hand (6) differ.

### Two-handed grip (a)

- No weapon seen has an Offhand Local hardpoint (live census: 0 on every rifle and launcher seen); the templates come from the data files, so a full scan needs a runtime walk of the Equipment store (census addition: log `+0x14`/`+0x18`/`+0x1c` per template).
- Support grab point (our data): along the barrel axis from the grip (the weapon origin) toward the muzzle hardpoint, e.g. a capsule over 40–70 % of grip→muzzle under the barrel; tuned per class later, or the Offhand Local hardpoint where a weapon has one.
- Pose only, through the hand bone: while the support hand grips, the gun's forward = from the main grip toward the support hand, up = the main hand's up made orthogonal; the main hand bone takes that rotation (the gun follows bone 83 through the engine's attachment, so the muzzle, aim and render agree), and the support hand's IK target is pinned to the grab point. No gameplay state: fire, ammo and inventory are untouched.

### Risks and open questions

- The left palm helper's (bone 61) frame vs the right's (bone 83): mirrored axes would flip the gun; the left grip pose needs a live measurement (the census can log both helpers in their hands' frames).
- Unknown inv `+0` readers beyond those listed (AI idioms, scripts' `GetWeapon` style bindings) see only the active gun.
- `Weapon_PullTrigger`'s VM-gated lookup and `Weapon_Reload`'s gate calls must be resolved live before transcription.
- Two guns busy at once with an inventory op from game code (a script unequip, DisableWeapons): the stock refusal while busy then leaves both in hand; the scene path releases both triggers first.
- Network: `FUN_006f9360` / `FUN_006fc660` replicate one in-hand gun.

## Frame placement (all plaintext `E8` call sites)

`Input_FrameUpdate` `0x004c9702` → `Player_FrameUpdate` `0x004c9811` → command drain `0x004c982b` → `HumanPhysics_FrameStep` → `AnimSystem_FrameUpdate` `0x004c990c` → `CameraTable_FillLoop` → `AttachSys_DispatchTasks` `0x004c99bb` → `AttachSys_Flush` `0x004c99c0` → `WeaponSystem_FrameUpdate` `0x004c99cd` → render.

| Step | Where | Why there |
|---|---|---|
| VR buttons → pad bytes | reimplemented `PadState_UpdateMasks`, call site `0x004fb723` | masks feed everything downstream this frame |
| Grab, stow, draw | before `0x004c9811` (MidHook) | the controller sees the new inv `+0` this frame; the link change composes in this frame's attachment pass |
| Prompt | reimplemented `Player_SetContextAction` (call `0x006a093e`) | inside `Player_FrameUpdate`, after the modes' offers; reads the prompt decided before `0x004c9811` |
| Aim ray | `Player_UpdateAimRay` call `0x006a09f6` | after the controller; uses last frame's muzzle |
| Fire direction | reimplemented `Weapon_UpdateFire`, call site `0x0051d0e9` | runs after `AttachSys_Flush`: this frame's muzzle |
| Release + throw impulse | after `0x004c99c0` (wrap `0x004c99cd`) | this frame's hand pose and controller velocity |
| Queue the player's attachments | before `AttachSys_DispatchTasks` (`0x004c99bb`) | the hand moves with our IK every frame; the stock queue follows the character's pose only |
| VR slot placement, only-the-player-draws | inside the reimplemented inventory functions, wherever the game calls them | the decisions belong to the functions that own them: no after-the-fact correction |

Hazards:
- A grab placed after `0x004c9811` costs a frame without fire.
- Never leave inv flags 2/4 set.
- `Weapon_PullTrigger` is first called on the second held RT frame: one frame of trigger latency (stock).

## OPEN

- **Live (2026-12-22), scenes and saves:** HQ exit, entry with a gun in hand (stowed into its own slot via Lua DisableWeapons), exit again; swapped slot order kept through HQ entry/exit; a save in swapped order and a save with the right-side gun held (saved as its slot) both load with the order preserved. The load path is the script's `SetAllWeapons` with the saved templates in slot order (census). Not yet seen: cutscenes and vehicle hijacks (only `Player_SetCinematicMode(off)` calls from Lua around the HQ), so cinematic mode stays log-only.

- **Saves** ([reverse_engineering/savegame.md](reverse_engineering/savegame.md)): the save holds no world state, only the master script's table; the player's guns are `tEquipment = {{template, reserve}, …}` from `LuaHuman_GetAllWeapons`, restored by `Human.Inventory.SetAllWeapons` (DestroyAllWeapons, then the loadout gives primary 1, then 2; our placement holsters them into slot 1, then slot 2). No link record or VR slot tag is ever saved: **list position is the slot.** Built (2026-12-22, not live-verified): `LuaHuman_GetAllWeapons` is reimplemented ([reimpl.md](reimpl.md)) and, for the VR player only, lists the primaries in slot order (`weapons::on_list_primaries`):
  - position 1 = slot 1's gun, position 2 = slot 2's gun;
  - a held VR slot gun is saved where the return rule would put it: its own slot if tagged and free, the first free one if untagged; otherwise (its own slot taken, or both full) it is left out (lost, like a drop: never 3 guns). Log: `weapons: save list: slot 1 …, slot 2 …; hand <gun> saved as slot N | left out (<rule>); …`;
  - unslotted (hidden, unreachable) guns are left out by the same rule; weapons that aren't VR slot guns (temporary links) follow in stock order; secondaries are stock; live state is untouched; every other human gets the stock list.
  - **Gap case (accepted flip):** slot 1 empty, slot 2 filled, hand empty → the list has one primary, and the load puts it into slot 1. It can't be carried: `SetAllWeapons`' table walk compacts the primaries (each entry resolved through its Equipment, entries without one skipped, a nil presumably ending the index walk), so no placeholder can hold position 1, and the save script turns each handle into `{template, reserve}`, which a placeholder would have to survive. Fixing it would need a change to `SetAllWeapons` (not wanted).
- **Reload gestures (backlog, decided 2026-12-22):** for now the two-hands design reloads instantly (`Weapon_Reload(w, 1)`); later a VR reload gesture drives the reload, built on the magazines (already separate attached parts) and a reimplemented `Weapon_Reload` whose finish the gesture triggers.

- **Live (2026-12-22), the engine-native slots work:** HQ exit fills both slots with the hand empty; draw from both shoulders (visible); stow; driving a distance, then draw; grab and fire with both slots full; draw, then swap in a ground gun; same-type stow adds ammo; NPC weapons (and an NPC on an emplaced gun) unchanged. Vehicles: the inventory doesn't change in a car (the gun stays in hand, visibility mode 1 empty-handed / 2 holding); no VR behaviour needed. Not yet run: save/load (the slot-order save list), the airstrike designator, a third gun.

- **Stowed guns stay attached** (2026-12-22, live-verified: drawn after driving a distance): a VR slot gun (and a third gun with no free slot) keeps the stock no-slot state (EquipmentLink hardpoint 0, hidden, physics out of the world) but is linked to the character's chest bone at the bone's position (`stow_vr_slot_gun` in `reimpl/weapons/inventory_holster.cpp`, `weapons::stow_parent`). Before, it had no parent and stayed where it was stowed, so it would hibernate on its own and wasn't spared by the dynamic-object sweep. The visibility pass only reads the hardpoint field, and the stock holster code counts a slot occupied only by a child on that slot's own hardpoint, so the link changes neither.

- **Draw showed nothing** (live 2026-12-22): the drawn gun was in hand but kept the slot's hidden bit (the stock equip never un-hides; stock draws follow the visibility pass). Fixed: the player-sourced equip shows the gun (`inventory_common.hpp` `show`, as `Inventory_DropWeapon` does). Live-verified 2026-12-22.
- At the HQ exit a gun `40005441` was placed into slot 1 and gone by the next frame (the script's give/loadout sequence, presumably); harmless, unexplained.

1. **Live census results** (2026-12-22, `debug_weapon_census`):
   - **Done:** hardpoints are bones (hand = 83, off-hand = 61) and bone names resolve as hardpoints; `Weapon_FireShot` reaches `Weapon_Fire`; vanilla trigger latency is 7 frames on average (the aim-ready gate); every weapon slot touched in the run is native after first use (all statically readable).
   - **Done (2026-12-22 run):** a bone hash works as a *link* parent (`Bone_Chest`, max off 0.00–0.06 m).
   - **Still open:** whether the weapon follows bone motion without an attachment queue; `EquipmentLink_OnLoaded`'s subject (it runs often, for streamed objects; the census logs it through a tap from the production wrap, which now owns the entry); reserve units.
2. **Kept objects and cleanup:** enemy drops are class-1 handles, which vanilla adds without cloning. They carry `0x02` (dynamic), which a despawn sweep reads ([weapon_inventory.md](reverse_engineering/weapon_inventory.md#ammo-and-cleanup-static-2026-12-22)). Held and stowed weapons are link children of the player, which the sweep spares. To be safe regardless of the link state, clear the flag on grab with the engine's own `SceneObject_ClearDynamicFlagTree` and set it again on release. When the sweep runs is open.
3. **Crate / level-placed weapons:** what ammo they carry, and whether the take-vs-ammo semantics differ for them. Schedule after the base system works.
4. **VR slots:** built (above). Open: zone thresholds for comfort (tune from the press/release log lines); the zones use the previous update's tracked poses (one frame late); a gun with no free slot (a third gun, or the held gun when a script's instant unequip other than DisableWeapons finds both slots full) stays hidden and unreachable until something re-holsters it (by the user's call, nothing does yet; DisableWeapons drops it instead, [Scenes](#scenes)); whether `EquipmentLink_OnLoaded` runs for the player's character before player 0 names it at a load (then its guns would get stock holsters, `+4` ≠ 0: the inventory log shows them as unslotted); saves keep the slots by list order (Saves, above; not live-verified).
5. **HUD** with three primaries (`HudWeapons_PollChanged` shows one holstered gun, inv `+0xc`, which the unequip points at the last stowed gun and a draw leaves as is): own display later.
6. **Stance:** whether to also hold stance 2 while a gun is held (command 3, posted before `0x004c982b`) for other systems. Its side effects (movement, camera) are unknown.
7. **Two hands:** planned, [Two hands](#two-hands-planned-open).
8. **Scripted weapon changes** in VR: `LuaHuman_StowWeapon` (animated holster) ends in the placement, so the gun lands in a VR slot; `LuaHuman_EquipWeapon` and the picker's draws are refused for the VR player (only the player draws). Whether a mission needs a scripted equip to stick (a check for the gun in hand) is untested. The airstrike designator (a temporary link) is equipped stock (the held gun goes to a VR slot); its removal goes through the picker (allowed while it's in hand) and the re-draw is refused, so the hand is empty afterwards. Not exercised yet.
9. **Vehicles** (log only): the static read is that a seat hides the held gun (visibility mode 1, inv `+0x28`) while it stays in hand (inv `+0`, link flag 1). The inventory log line records hand, link flags, hidden, mode and flags on change; a car enter/exit run settles it before any behaviour change.
