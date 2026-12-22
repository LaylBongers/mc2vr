# Weapon fire chain (player, on foot)

From the trigger to the projectile. Static, 2026-12-22, except where marked live. Per-address detail is on the Ghidra plates (`Weapon_*`, `Projectile_*`). Input layer: [pad_input.md](pad_input.md). Aim ray: [player_input.md](player_input.md#aim-ray). Mod-side use: [../weapons.md](../weapons.md).

**"VM" in this note** (checked 2026-12-22) means the `jmp [slot]` thunk's **file** slot value points to a stub that enters the VM entry `0x01b950a0` (plain `push blob; call` or the obfuscated `push; push; push; pushfd; sub [esp+4],k; popfd; ret` form). The **runtime** slot values are not read yet. The loader can patch such slots to native forwarders, and `vm_thunks_runtime.csv`'s "unpatched" is known to be wrong at least once ([securom_vm.md](securom_vm.md)). OPEN: read them live with `debug_vm_dump`. Functions whose slot only replaces a stolen prologue instruction are plaintext and not labelled VM ([securom_vm.md](securom_vm.md), stolen-instruction slots).

## Chain

1. **Controller** (`ControllerPlayer_UpdateOnFoot`, the plaintext part after its VM `jmp` at `0x0069cda8`, `0x0069cdae–0x0069e664`, readable only in the listing):
   - While RT is held and the gun can fire (`Weapon_CanFire`), it posts character command 3 (arg 2) to **raise the stance**.
   - From the second held frame it calls `Weapon_PullTrigger(weapon, 0)` (VM); thrown weapons fire at once.
   - Can't fire: auto-reload if `Weapon_CanReload`, else `Weapon_DryFire`. On release: `Weapon_ReleaseTrigger` (clears RuntimeWeapon `+0x26` bit 0x10).
   - While the stance is raised and not in aim mode: `Weapon_SetAimPoint(weapon, player +0x124)`.
   - The weapon is RuntimeInventory `+0` ([weapon_inventory.md](weapon_inventory.md)).
2. **`WeaponSystem_FrameUpdate`** (after the attachment flush) → `WeaponSystem_UpdateWeapons` → `Weapon_UpdateFire(rw, weapon, dt)` (`__stdcall`, only call site `0x0051d0e9`) for each weapon:
   - It counts down the refire timer.
   - (Aim point dirty or trigger held) and the owner's stance is 2: direction `+0xc` = normalize(aim point − muzzle).
   - **Player fire gate**, all of the following; otherwise it waits (`+0x32` bit 2):
     - the trigger is held and `Weapon_CanFireNow` passes (clip > 0, timer ≤ 0);
     - the owner-inventory gate: the weapon is inv `+0`, inv `+0x24` == 0, inv `+0x2c & 6` == 0;
     - the direction is within `MaxAimAngle` of the muzzle's forward axis;
     - **the aim-ready bit** (human-state `+0x3c & 0x20`), which only the animation graph sets ([below](#aim-and-animation-coupling)).
     
     So vanilla fire latency is the stance-raise blend. AI checks the angle only.
   - Then `Weapon_FireShot(weapon, rw, wcomp, pose|0)`. Plaintext body (stolen-instruction slot, gate `0x00563e93`). It posts an owner event (`0xd3d137bc`, VM stub) and a per-owner fired timer (`FUN_00589640`). For guns it returns `Weapon_Fire(…)` (`0x0051f615`); thrown and placed weapons take their own paths.
3. **`Weapon_Fire`:** origin = the muzzle hardpoint (`Weapon_GetMuzzlePose`, cycled per barrel). Direction = `+0xc`, clamped to `MaxAimAngle` around the muzzle's forward axis (straight along the muzzle if `MaxAimAngle` ≤ 0). Per bullet: `Weapon_ApplyScatter`, then `Projectile_Spawn` → `Projectile_InitFromSpawn`.
   - It also does all the bookkeeping:
     - clip − 1 (`0x0051eaf3`); refire timer += period (`0x0051eb77`); fired event `0x2c49adc9`;
     - camera shake (`wcomp+0x58`);
     - muzzle flash: an FX object spawned at the hardpoint and linked to the weapon (`wcomp+0x50 & 0x200`); shell eject (`+0x51 & 1`);
     - a linked sub-weapon (`+0x50 & 0x2000`).
4. **`Projectile_InitFromSpawn`:** network-replicated init. Owned shots are re-aimed along the weapon's forward axis at the muzzle-to-aim-point distance. Live 2026-11-11: it reads the owner's `+0x124` only in firing windows.

- **Other `Weapon_Fire` callers:** LB quick-throw (`FUN_0069e790`), thrown release on animation states (`FUN_00519680`), a data-driven animation event in `Human_HandleInventoryMessage`, and AI.
- **Commands:** `Weapon_ExecuteCommand` ops: 0 pull, 1 release, 2 reload, 3 aim point, 4 aim dir, 7 owner, 8 switch primary.

## State

- **RuntimeWeapon:** `+0` aim point, `+0xc` aim dir, `+0x2c` refire timer; `+0x26` bits 0x10 trigger held, 0x20 aim point dirty; `+0x32` bits 1 reloading, 2 waiting for aim, 4/8 minimum-shot / release-after-shot.
- **Weapon component** (`0x017bdc58`): `+0x34` muzzle hash, `+0x3c` refire period, `+0x40`/`+0x44` MaxAimAngle/AI, `+0x48` current scatter, `+0x50` flags (bit 3 human-held).
- **Human-state component** (`0x017be9c8`):
  - `+0x3c` u16 flags: bits 0–1 stance; `0x20` aim-ready; `0x80` subdued/knockdown; `0x800` context/carry gate; `0x4000` disables the direction override.
  - `+0x3e` bit 0: aim mode.
  - `Weapon_UpdateFire` writes the body-relative aim yaw (±45°) to `+0x1c` / `+0x24` for the animation.
  - `+0x28`/`+0x2c`: yaw/pitch override angles. Nonzero without `0x4000`, they **replace** the direction.

## Aim and animation coupling

- **Stance:** character command 3 (`HumanPhysics_ApplyCommand`, jump table `0x00427214` → `0x00427056`) sets `+0x3c` bits 0–1 = record `+0x14` & 3. In some actor states it also posts anim event `0xb4da003b`.
  - The controller raises it (extra 2) on RT at `0x0069d92a` / `0x0069da0c`, and lowers it (0) at `0x0069c99a`, `0x0069cbc8` and `0x0069d43f`.
  - Aim-mode raises (`0x0069e057`, `0x0069e29e`) are gated by player `+0x464` (`LuaPlayer_SetAimMode`). They apply only on entering LT aim, so it's not a sticky raise.
- **Aim-ready** (`+0x3c & 0x20`): set only by `HumanAnim_UpdateAimBlend` when its blend node (`+0x11a8`) reaches full weight; `FUN_00740770` clears it.
- **No writer in plaintext** for `+0x28`/`+0x2c` or for `+0x3e` bit 0. They're probably VM event handlers (`0xe861bc73` for aim mode). `FUN_006a9cf0` (a PlayerMode) reads the override and toggles `0x4000`.
- **Against our pose writer:** the aim graph feeds the stock animation (`AnimPoseController`, priority 5). Our priority-20 controller overwrites every bone it writes, so there is no fight, except on bones we don't write (helper bones 99–115, fingers).

## Reload, aim mode, scatter

- **Reload:** X, plus `Weapon_CanReload` → `Weapon_Reload(weapon, 0)` (cdecl, VM stub, returns bool; callable, as Lua's `Weapon.Reload` does).
- **Aim mode:** LT in idle state `0x12c07b18` posts `0xe861bc73` and camera event `0xf30a4095`; exit posts `0xab3b572b`.
- **Scatter:** `Weapon_UpdateScatter` clamps `+0x48` to ScatterMin/Max, or to ScatterAimModeMin/Max while the owner is in aim mode.

## OPEN

- Semi- vs full-auto: inside `Weapon_PullTrigger` (VM stub).
- Whether stance 2 has effects beyond weapons (movement speed, camera).
- The `FireFromReticle` consumer (guess: weapon component `+0x50` bit 7 → projectile spawn flag bit 0).
- The writers of aim mode (`+0x3e`) and of the override (`+0x28`/`+0x2c`): VM handlers, to be checked live.
