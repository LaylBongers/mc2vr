# Weapons in VR (OPEN — design + plan)

Held weapons become VR-interactable: grabbed by the tracked hand, fired along the barrel, stowed on two shoulder slots. Game side:
- [weapon_inventory.md](reverse_engineering/weapon_inventory.md): ownership, vanilla pickup, ammo;
- [weapon_attachment.md](reverse_engineering/weapon_attachment.md): pose, hardpoints, physics;
- [weapon_fire.md](reverse_engineering/weapon_fire.md): trigger to projectile;
- [pad_input.md](reverse_engineering/pad_input.md): logical buttons.

Body and hands: [full_body.md](full_body.md). Controllers: [input_injection.md](input_injection.md).

## Target design

- **Two shoulder slots.** Reach over the right shoulder for slot 1 and the left for slot 2 (Boneworks-style), grip to draw.
- **Grab, not pick up.** Grabbing a ground weapon at its grab point holds that same object in the hand and makes it usable at once. It doesn't join the inventory until it's stowed. The vanilla "pick up" (straight into the inventory, or add ammo) has no VR equivalent at grab time.
- **Drop is permanent.** A weapon you let go of falls to the ground. To keep it, stow it. A drawn weapon leaves its slot empty until it's stowed again.
- **Same-type stow adds ammo.** Stowing into either slot when either slot holds the same type (same AmmoTemplate) adds ammo to the carried weapon and consumes the stowed one.
- **Intent icon** in front of the player shows what releasing at the shoulder will do: stow, or add ammo.

## Engine mapping (plan, from the static RE)

Everything goes through the game's own operations. Vanilla's two-weapon cap exists only in `Human_PickupWeapon`, which VR doesn't call, so three owned primaries (hand plus two slots) are allowed.

- **Held** = owned plus equipped: `Inventory_AddWeapon` + `Inventory_EquipWeapon`. The player controller fires, aims and reloads RuntimeInventory `+0`. `Weapon_UpdateFire`'s owner-inventory gate needs weapon == inv `+0`, and the HUD and max reserve read the owner. So a held weapon needs this state.
  - **On the grabbed object itself, no clone** (decided 2026-12-22). Vanilla re-links the ground object itself for non-ordinary handles, so this is an engine path. The inventory stores the stowed weapons; a drawn weapon is simply held until it's stowed again. New object types aren't needed so far.
- **In a slot** = owned, not in hand, attached to a shoulder by our own `RuntimePhysicalLink` record (`Relation_Set`; parent = an existing player hardpoint, local = our shoulder offset). The VR slot index is our own state.
- **Stow** = our own `Inventory_VrStow`, modelled on the engine's instant unequip (`Inventory_OnHolsterDone(h, 0)` → `Inventory_Unequip`): link flag 1 cleared, inv `+0` = 0, inv `+0xc` = weapon, event `0xd8db0afe`, then our shoulder link. This avoids `Inventory_FindFreeHolsterSlot`, which would stack both slotted guns on one hardpoint or hide the third.
- **Draw** = `Inventory_EquipWeapon` on the slotted weapon, then our hand attach. Never the picker paths (`Inventory_SwitchPrimary`, `Inventory_HolsterPrimary`, `Inventory_DrawPending`): those play the stow animation, set inv flag 4 (which blocks firing) and pick an arbitrary gun.
- **Release** = `Inventory_DropWeapon`, then our impulse from the controller's velocity (actor vt `+0x90`) in place of the stock (0, 2, 0).
- **Same-type stow** = add the stowed object's clip plus reserve to the carried weapon's reserve (RuntimeWeapon `+0x24`, capped at the template max plus the upgrade modifier), then `Object_DestroyPickup` (decided 2026-12-22: the real ammo, not vanilla's fixed AmmoValue).
- **Ground weapon ammo:** a weapon carries what vanilla would give on a "take" pickup (decided 2026-12-22). Vanilla's take copies the ground object's own clip and reserve, and `Inventory_DropWeapon` sets an AI dropper's reserve to a fraction of max. So enemy drops need no change: the stock drop already fills in the ammo.
- **Pose in hand:** the engine already puts the weapon's grip hardpoint on the hand hardpoint, through the published bones, which our full-body IK pins to the controller. If the hand hardpoint is under the hand bone, posing is free; if it's on a helper bone (99–115), our pose writer drives that bone too. Muzzle, firing and rendering agree within the frame.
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
- **Suppressed in VR:** RB (0x15) and D-pad right (4) (not emitted at the pad layer); the Y pickup prompt and press (ids 2/3 filtered at the `Player_SetContextAction` call `0x006a093e`; the press reads player `+0x88`/`+0x8c`, so both go).

## Frame placement (all plaintext `E8` call sites)

`Input_FrameUpdate` `0x004c9702` → `Player_FrameUpdate` `0x004c9811` → command drain `0x004c982b` → `HumanPhysics_FrameStep` → `AnimSystem_FrameUpdate` `0x004c990c` → `CameraTable_FillLoop` → `AttachSys_DispatchTasks` `0x004c99bb` → `AttachSys_Flush` `0x004c99c0` → `WeaponSystem_FrameUpdate` `0x004c99cd` → render.

| Step | Where | Why there |
|---|---|---|
| VR buttons → pad bytes | reimplemented `PadState_UpdateMasks`, call site `0x004fb723` | masks feed everything downstream this frame |
| Grab, stow, draw | before `0x004c9811` (wrap) | the controller sees the new inv `+0` this frame; the link change composes in this frame's attachment pass |
| Prompt filter | `Player_SetContextAction` call `0x006a093e` | inside `Player_FrameUpdate`, after the mode's context offer |
| Aim ray | `Player_UpdateAimRay` call `0x006a09f6` | after the controller; uses last frame's muzzle |
| Fire direction | reimplemented `Weapon_UpdateFire`, call site `0x0051d0e9` | runs after `AttachSys_Flush`: this frame's muzzle |
| Release + throw impulse | after `0x004c99c0` (wrap `0x004c99cd`) | this frame's hand pose and controller velocity |
| Re-apply shoulder links | after `EquipmentLink_OnLoaded` / `SetAllWeapons` | both re-holster every link through the stock path |

Hazards:
- A grab placed after `0x004c9811` costs a frame without fire.
- Never leave inv flags 2/4 set.
- `Weapon_PullTrigger` is first called on the second held RT frame: one frame of trigger latency (stock).

## OPEN

1. **Live census:**
   - the 12 + 4 weapon `jmp [slot]` runtime values (list in [weapon_fire.md](reverse_engineering/weapon_fire.md), [weapon_inventory.md](reverse_engineering/weapon_inventory.md), [weapon_attachment.md](reverse_engineering/weapon_attachment.md)), read in gameplay after firing, reloading and a pickup;
   - which bones the player's EquipRemoteHardpoint, a weapon's grip and its muzzle resolve to;
   - whether a bone hash works as a link parent;
   - whether a standing human re-queues its attachments every frame;
   - when `EquipmentLink_OnLoaded` runs.
2. **Kept objects and cleanup:** a dropped weapon carries instance record `+0x1a` bit 2 (guess: cleanup-eligible; no reader found). Find the reader and check that it can't despawn an owned (held or stowed) weapon. If it can, clear the bit on grab and restore it on release.
3. **Crate / level-placed weapons:** what ammo they carry, and whether the take-vs-ammo semantics differ for them. Schedule after the base system works.
4. **Shoulder slot parent:** which player hardpoint (or bone) to hang the slots on, and their offsets.
5. **HUD** with three primaries (`HudWeapons_PollChanged` shows one holstered gun): replace with the VR intent icon / own display.
6. **Stance:** whether to also hold stance 2 while a gun is held (command 3, posted before `0x004c982b`) for other systems. Its side effects (movement, camera) are unknown.
7. **One gun per hand?** `Inventory_EquipWeapon` has one in-hand primary. Holding a second gun in the other hand (dual wield, `bDualWield`) is out of scope for now. The off-hand grip on the same gun (`Offhand*` hardpoints) is a pose-only matter.
