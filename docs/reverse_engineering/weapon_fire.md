# Weapon fire chain (player, on foot)

From the trigger to the projectile. Static, 2026-12-22, except where marked live. Per-address detail is on the Ghidra plates (`Weapon_*`, `Projectile_*`). Input layer: [pad_input.md](pad_input.md). Aim ray: [player_input.md](player_input.md#aim-ray). Mod-side use: [../weapons.md](../weapons.md).

**Slots are lazily patched to native code** ([vm_thunk_patches.md](vm_thunk_patches.md#lazy-patching-live-2026-12-22-debug_weapon_census)). Runtime targets seen live (2026-12-22), all plain in the file image and statically readable:
- `Weapon_PullTrigger` → `0x024e6a10` (native, in `.securom`);
- `Weapon_Reload` → `0x004bc0c0`;
- the `Weapon_FireShot` prologue → its gate `0x00563e93`;
- the FireShot owner event `0x004f2440` → `0x00471ed1`;
- the human-state getter `0x004246f0` → `0x00632c60`;
- the `ControllerPlayer_UpdateOnFoot` mid-body `jmp` (`0x0069cda8`) → `0x0047f2f6` (a gate back into the body, so the whole controller is plaintext).

`Weapon_DryFire` wasn't exercised (still unpatched).

## Chain

1. **Controller** (`ControllerPlayer_UpdateOnFoot`, the plaintext part after its VM `jmp` at `0x0069cda8`, `0x0069cdae–0x0069e664`, readable only in the listing):
   - While RT is held and the gun can fire (`Weapon_CanFire`), it posts character command 3 (arg 2) to **raise the stance**.
   - From the second held frame it calls `Weapon_PullTrigger(weapon, 0)` (native `0x024e6a10`); thrown weapons fire at once.
   - Can't fire: auto-reload if `Weapon_CanReload`, else `Weapon_DryFire`. On release: `Weapon_ReleaseTrigger` (clears RuntimeWeapon `+0x26` bit 0x10).
   - While the stance is raised and not in aim mode: `Weapon_SetAimPoint(weapon, player +0x124)` (the aim ray's point, [player_input.md](player_input.md#aim-ray); for the VR player with a gun in hand it's along the barrel).
   - The weapon is RuntimeInventory `+0` ([weapon_inventory.md](weapon_inventory.md)).
2. **`WeaponSystem_FrameUpdate`** (after the attachment flush) → `WeaponSystem_UpdateWeapons` → `Weapon_UpdateFire(rw, weapon, dt)` (`__stdcall`, only call site `0x0051d0e9`) for each weapon:
   - It counts down the refire timer.
   - (Aim point dirty or trigger held) and the owner's stance is 2: direction `+0xc` = normalize(aim point − muzzle).
   - **Player fire gate**, all of the following; otherwise it waits (`+0x32` bit 2):
     - the trigger is held and `Weapon_CanFireNow` passes (clip > 0, timer ≤ 0);
     - the owner-inventory gate: the weapon is inv `+0`, inv `+0x24` == 0, inv `+0x2c & 6` == 0;
     - the direction is within `MaxAimAngle` of the muzzle's forward axis;
     - **the aim-ready bit** (human-state `+0x3c & 0x20`), which only the animation graph sets ([below](#aim-and-animation-coupling)).
     
     So vanilla fire latency is the stance-raise blend. AI checks the angle only. **Live:** RT press → first `Weapon_Fire` averaged 7 frames (max 19), tracking RT press → aim-ready (6.3, max 19).
   - Then `Weapon_FireShot(weapon, rw, wcomp, pose|0)`. Live: `Weapon_Fire`'s only caller seen is `0x0051f626` in `Weapon_FireShot`, for the player's and NPCs' guns. Plaintext body (stolen-instruction slot, gate `0x00563e93`). It posts an owner event (`0xd3d137bc`, VM stub) and a per-owner fired timer (`FUN_00589640`). For guns it returns `Weapon_Fire(…)` (`0x0051f615`); thrown and trigger (class 2, the C4 detonator) weapons take their own paths (`Weapon_FireShot_Body`, [explosives.md](explosives.md)).
3. **`Weapon_Fire`:** origin = the muzzle hardpoint (`Weapon_GetMuzzlePose`, cycled per barrel). Direction = `+0xc`, clamped to `MaxAimAngle` around the muzzle's forward axis (straight along the muzzle if `MaxAimAngle` ≤ 0). Per bullet: `Weapon_ApplyScatter`, then `Projectile_Spawn` → `Projectile_InitFromSpawn`.
   - It also does all the bookkeeping:
     - clip − 1 (`0x0051eaf3`); refire timer += period (`0x0051eb77`); fired event `0x2c49adc9`;
     - camera shake (`wcomp+0x58`);
     - muzzle flash: an FX object spawned at the hardpoint and linked to the weapon (`wcomp+0x50 & 0x200`); shell eject (`+0x51 & 1`);
     - a linked sub-weapon (`+0x50 & 0x2000`).
4. **`Projectile_InitFromSpawn`:** network-replicated init. Owned shots are re-aimed along the weapon's forward axis at the muzzle-to-aim-point distance. Live 2026-11-11: it reads the owner's `+0x124` only in firing windows. In VR the aim point lies on the barrel's ray (the reimplemented `Player_UpdateAimRay`), so the distance is the barrel's range to what it points at.

- **Other `Weapon_Fire` callers:** LB quick-throw (`FUN_0069e790`), thrown release on animation states (`FUN_00519680`), a data-driven animation event in `Human_HandleInventoryMessage`, and AI.
- **Commands:** `Weapon_ExecuteCommand` ops: 0 pull, 1 release, 2 reload, 3 aim point, 4 aim dir, 7 owner, 8 switch primary.

## State

- **RuntimeWeapon:** `+0` aim point, `+0xc` aim dir, `+0x2c` refire timer; `+0x26` bits 0x10 trigger held, 0x20 aim point dirty; `+0x32` bits 1 reloading, 2 waiting for aim, 4/8 minimum-shot / release-after-shot.
- **Weapon component** (`0x017bdc58`): `+0x34` muzzle hash, `+0x3c` refire period, `+0x40`/`+0x44` MaxAimAngle/AI **as cosines** (live 0.980 / 0.966, about 11° / 15°), `+0x48` current scatter, `+0x50` flags (bit 3 human-held).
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
- **No writer in plaintext** for `+0x28`/`+0x2c` or for `+0x3e` bit 0. They're probably VM event handlers (`0xe861bc73` for aim mode). `PlayerModeBinoculars_UpdateControls` (a PlayerMode) reads the override and toggles `0x4000`.
- **Against our pose writer:** the aim graph feeds the stock animation (`AnimPoseController`, priority 5). Our priority-20 controller overwrites every bone it writes, so there is no fight, except on bones we don't write (helper bones 99–115, fingers).

## Reload, aim mode, scatter

- **Pull trigger** (`Weapon_PullTrigger`, native `0x024e6a10`, `(weapon, bAlt)`): refuses while the trigger is held or the owner's inventory is busy or switching. For guns it refuses on `+0x32 & 8`, sets `+0x32 |= 4` (at least one shot) and cancels a pending auto-reload. For all classes it sets `+0x26 |= 0x10` and inv `+0x20` = weapon. No semi-auto flag exists: fire is continuous at the refire rate while the trigger is held, and a release before the first shot still fires once (`+0x32` bit 8). After the last round, bit 0x10 requests the auto-reload.
- **Reload:** X, plus `Weapon_CanReload` → `Weapon_Reload(weapon, 0)` (cdecl, native `0x004bc0c0` = `Weapon_Reload_Native`, returns bool; callable, as Lua's `Weapon.Reload` does). Full clip or no reserve (not infinite) → true, nothing done. A human-held gun without bForce starts the animated reload: refused while inv flag 4 or another busy weapon; `+0x32 |= 1`, inv `+0x20` = weapon, event `0xe8b72721`; the reload animation's message finishes it (`Human_HandleInventoryMessage` → `Weapon_FinishReload(inv +0x20, 0, 0)`). **bForce = 1** (or a non-human-held gun) finishes at once: `Weapon_FinishReload` → `Weapon_CompleteReload`.
- **Aim mode:** LT in idle state `0x12c07b18` posts `0xe861bc73` and camera event `0xf30a4095`; exit posts `0xab3b572b`.
- **Scatter:** `Weapon_UpdateScatter` clamps `+0x48` to ScatterMin/Max, or to ScatterAimModeMin/Max while the owner is in aim mode (both pairs per weapon type, one tuning component). Each bullet adds the per-shot increment (`Weapon_ApplyScatter`, a random cone of half-angle `+0x48`°). Recovery runs faster with the trigger released (×2 vs ×0.5). **Stance plays no part (static, 2026-12-23):** no stance or crouch input in either function, and they are the only plaintext writers of `+0x48`. The stock "crouch-zoom" aim ([camera_classes.md](camera_classes.md)) tightens precision only through the aim-mode bit (`+0x3e` bit 0), and only as much as each weapon's aim-mode range is below its normal one.
  - **Values** (component `WeaponScatter`, degrees, static from the TDB: [tdb_format.md](tdb_format.md); `tools/tdb_dump.py … dump WeaponScatter`). Normal min–max → aim-mode min–max, per-shot growth:

    | weapon | normal | aim mode | per shot |
    |---|---|---|---|
    | Assault Rifle | 1.5–3 | 1.5–1.5 | 0.2 |
    | Automatic Rifle | 3–4 | 2–3 | 0.2 |
    | Bullpup Rifle, Carbine | 1–2 | 1–1.5 | 0.2 |
    | Combat Rifle | 1–1.5 | 1–1.25 | 0.1 |
    | SMG | 2.5–3 | 2–2.5 | 0.2 |
    | Machine Pistol (all) | 3–5 | 2.5–4 | 0.2 |
    | Light MG | 3–4 | 2.5–3 | 0.2 |
    | Pistol (all) | 2–2.5 | 1.5–1.5 | 0.2 |
    | Hunting Pistol | 1–3 | 0.5–3 | 0.2 |
    | Covert Pistol | 2–2.5 | 1–2 | 0.2 |
    | Sniper Rifle, Anti-Material Rifle | 0–3 / 0.25–4 | 0–2 / 0–3 | 1 |
    | Shotgun | 4–4 | 4–4 | 0.2 |
    | Minigun | 3–5 | 3–5 | 0.2 |
    | RPG | 1.25–1.25 | 1.5–1.5 | 0.2 |
    | Coilgun | 0–0 | 1.5–1.5 (the default) | 0 |

    Aim mode mostly lowers the ceiling (less bloom when firing a burst) rather than the first-shot spread. It does nothing for the shotgun and minigun, and it widens the RPG and coilgun (their aim-mode pair is left at the 1.5 default). Most vehicle-mounted guns keep the default 1.5 everywhere. `LowSkillScatter` and `CenterBias` (also per weapon) aren't read by the two scatter functions; their readers (AI skill?) are OPEN.

## Controller RT block (static 2026-12-22)

Exact logic at `0x0069d845–0x0069daa8` (pre-comment there), for the gun in hand (EDI = inv `+0`, ESI = its RuntimeWeapon) and the per-player controller state (`[esp+0x54]`: `+0x25` "could fire while held", `+0x10`/`+0x14` a timestamp from `0x00dcaad4` per held gun frame):
- **RT held** (thunk `0x004be0a0`, id 0x14), unless `FUN_004be0e0(player)` and store `0x017bd348`(weapon) `+0x20` == 1, or the frame's gate `[esp+0x17]` is clear:
  - `Weapon_CanFire(weapon)` → `+0x25` = 1; for a gun: reloading (`+0x32 & 1`) → anim event `0xfa39962e`; stance raise (`CharCmdQueue_Post` id 3, extra 2); on the press frame (`Input_WasPressed`) it stops there. Then `Weapon_PullTrigger(weapon, 0)` (thrown / placed: at once).
  - Can't fire → `Weapon_CanReload` → `Weapon_Reload(weapon, 0)`; else if `Weapon_IsOutOfAmmo(weapon)` (clip and reserve 0, not infinite, not reloading): on the press or with `+0x25` set → `+0x25` = 0, `Weapon_DryFire(EAX = weapon)`; then the stance raise and the event `0x4997b44a` (`FUN_004b7ba0` → `FUN_004f1260`) every such frame.
- **RT released** (`Input_WasReleased`): `FUN_0069b930` (the aim) → `Weapon_ReleaseTrigger(weapon, <float from it>, 0)`.
- **X** (id 7, `0x0069d5b2`): `Weapon_CanReload` → `Weapon_Reload(weapon, 0)`. **LB** (0x12, `0x0069dc24`): the same shape for the secondary (`[esp+0xe4]`, inv `+4`).
- Inventory fields read on the way: inv `+0` only; the busy / switching / locked checks are inside `Weapon_CanFire`, `Weapon_PullTrigger`, `Weapon_Reload` and `Weapon_ReleaseTrigger` (below).
- **Conventions** (from the block, 2026-12-22): `Weapon_CanFire` cdecl(w) → AL; `Weapon_CanReload` EAX = w → AL; `Weapon_Reload` thunk `0x0051f970` cdecl(w, bForce); `Weapon_IsOutOfAmmo` EAX = w → AL; `Weapon_DryFire` EAX = w; the stance raise is `CharCmdQueue_Post(ECX = &{human, 3, three floats from 0x011756f0, 2})` (0x18 bytes); the dry-fire event is `Event_BuildRecord30` (`0x004b7ba0`: ECX = human, EAX = 0x30-byte buffer, stack (id, human, human, weapon, 0, 0, 0), XMM0 = 50.0; `ret 0x1c`) → `FUN_004f1260(record)` (`ret 4`). The anim event on a press while reloading goes to `EventQueue12_Post({human, 0xfa39962e, 0})`.

## One busy weapon per inventory

inv `+0x20` (static 2026-12-22, plates `Weapon_PullTrigger`, `Weapon_ReleaseTrigger`, `Weapon_Reload_Native`, `Inventory_OnHolsterDone`):
- `Weapon_CanFire` (`0x0051e2d0`, plaintext; inline gate `0x004e0ffa` loads the sub-weapon store from the runtime slot `0x024db1dc`) refuses while inv `+0x20` holds **another** weapon, or inv flags 4 / 8. So the controller's RT block takes the dry-fire branch for a second gun.
- `Weapon_PullTrigger` refuses while inv `+0x20` holds **any** weapon, or inv flags 4 / 8 (flag 0x10: event `0x1958ad94`, refused); it sets inv `+0x20` = weapon. Native `0x024e6a10` read in full (plate): its one VM gate (`0x01aa0200`, a constant resolver through `[0x022751dc]`) yields the store whose `+0x50 & 0x40` decides clearing the needs-reload bit; that's the weapon component store `0x017bdc58` (the same field and bit `Weapon_Reload_Native` reads from that store by address). Its inventory store comes from the runtime slot `0x024ddbc8`.
- `Weapon_ReleaseTrigger` refuses unless inv `+0x20` is its weapon and the inventory isn't locked. Guns: with a minimum shot pending it sets `+0x32 |= 8` (release after the shot) instead; otherwise inv `+0x20` = 0 unless reloading. It clears `+0x26` bit 0x10 (posting `0x603e7b14`) and rw `+0x20`.
- `Weapon_Reload` refuses while another weapon is busy and makes its weapon busy; the reload animation finishes inv `+0x20`. **Except bForce:** it skips the inventory entirely (no busy check, no inv `+0x20` write): `+0x32 |= 1`, event `0xe8b72721`, `Weapon_FinishReload` at once.
- `Inventory_Unequip` (native `0x02974000`) has no busy check; `Inventory_OnHolsterDone` holds it.
- `Inventory_SetWeaponVisibility` calls `Weapon_ResetOnHide` (`0x0051b090`) on every weapon it hides (every frame on foot for holstered primaries): trigger and aim-dirty bits cleared, a reloading gun's reload completed (`Weapon_Reload(w, 1)`), refire 0, inv `+0x20` cleared if it's that weapon. With inv `+0` as the only "in hand", a second in-hand gun would be reset every frame.
- Every inventory operation refuses while a non-reloading busy weapon exists (`Inventory_OnHolsterDone`, the equip / draw / switch reimplementations' `ready()`).
- So the engine can't fire or reload two guns of one human at once. The VR player's per-hand rule (the other hand's busy gun doesn't count) is in the reimplementations of all of these but `Weapon_Reload` / `Inventory_Unequip` (unchanged; bForce / no check). Per-gun state is on the weapon (`+0x26` bit 0x10, `+0x32` bit 1). Mod-side: [../weapons.md](../weapons.md#two-hands-open).

## OPEN

- `FUN_004be0e0` / store `0x017bd348` `+0x20` (the RT skip).
- Whether stance 2 has effects beyond weapons (movement speed, camera).
- The `FireFromReticle` consumer (guess: weapon component `+0x50` bit 7 → projectile spawn flag bit 0).
- The writers of aim mode (`+0x3e`) and of the override (`+0x28`/`+0x2c`): VM handlers, to be checked live.
