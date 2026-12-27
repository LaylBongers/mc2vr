# Vehicle seat animations: which clip a rider plays, and where

From a vehicle seat to the concrete Animation file a rider plays, and the frame its pose lives in. Static + from the data, 2026-12-27 (throwaway scripts). Plates: `AnimHandle_Resolve`, `RiderAnim_FillVehicleTableKey`, `RiderAnim_LookupVehicleTable`, `AnimationTable_FindBestRow` (label, mutated native), `Rider_PostSteerAnim`. Clip decoding: [animation_format.md](animation_format.md). Occupancy timeline: [vehicle_occupancy.md](vehicle_occupancy.md).

## AnimationTable files

- Type `AnimationTable` (`207359C7`), 15 files in the resident blocks (vz `resident_P000_Q3`, shell). UCFX: `INFO` `{u16 6, u16 columns, u16 rows}`, `TYPE` one `{name NUL, u16 type}` per column (2 int, 3 float, 4 hash, 8 index into `ASTO`), optional `ASTO`, `VALU` rows × columns u32, row-major.
- Row 0 is the **wildcard row**: its key cells hold `27DE7135`, the "any" value, and its value cells the defaults. A cell equal to row 0's is a wildcard.
- **Lookup** (`AnimationTable_FindBestRow`, thunk `0x0067ce70` → runtime `0x005ab4b0`): candidates are the rows whose every key column equals the key or the wildcard; each scores +2 per exact column and +1 per wildcard; the highest wins, the first on ties.
- The ones that matter here:

| file | name | key columns → values |
|---|---|---|
| `6802C321` | `ActionTable` (every human's `HumanAnimationSystem.ActionAnimationTable`) | Stance, Action, AimState, Tandem, Seat, Target, ActionDirection, DamageDirection → AnimationHandles, PartitionMask, Looping, Driven, ActionMask, LocomotionMask (1,020 rows) |
| `182624E1` | vehicle animation table | Handle, VehicleClass, VehicleName, SeatName, MountedEquipmentClass, MountedEquipmentName → Animation, MinTimeScale, MaxTimeScale (2,848 rows) |
| `E00B080C` | human animation table | Handle, Gender, CharacterName, Primary/InUse EquipmentClass/Name → Animation (index into `ASTO`: a clip list), time scales |
| `AB8FE34B` | transitions | FromHandle, ToSequence, SequenceIndex → TransitionType, TransitionDuration (0.125 s for the seat poses), TransitionAnimation |

  The others are sound sets, engine gearing and spawn/threat tables.
- `HumanStateTable` (`ECE70371`, type of the same name) is the human state graph (`stns`/`actn`/`AINF`/`TRNS` chunks); not needed to resolve seat clips.

## Seat → clip

1. **The seat's name:** `SeatLink.NAME` of the vehicle's link row (W8: `seat_driver` `F8B8325F`, `seat_front_right`, `seat_rear_left`, `seat_rear_right`). 874 of the 892 driver seats are `seat_driver`.
2. **Action → handle:** `ActionTable` with Stance `InVehicle` (`5E2CD838`), Seat = that name, Action = the current action. For `seat_driver`: `idle` → `340FE8DB`, the car steer events (`Rider_PostSteerAnim`) `31884D47` / `6AC757B5` (left, < −0.1 / < −0.8) → `87015E22` / `864150F0`, `1B83964E` / `41560D60` (right) → `EE2DAFCD` / `9349CEE7`, all looping; the analog event `C915BF18` → `FB7333DF`. The centre event `2CF5015A` has no row (inferred: idle stays).
3. **Handle → clip** (`AnimHandle_Resolve`): a rider goes through the vehicle table, keyed by `RiderAnim_FillVehicleTableKey` with the **vehicle's** `VehicleAnimationSet` `{VehicleClass, VehicleName}` (`Car` … `Motorcycle` `A14A4912` / `Sportbike` `2757EB4E`) and the seat's name. `RiderAnim_LookupVehicleTable` keeps the best row only if its class and name are exact or wildcard, else the default clip `9D886544` (the tank driver's idle).
4. W8 (`56A2414D` / `7B978FE6`, no rows of its own: the class rows apply): idle `443366EE`, steer L2 `A8428A4B`, L1 `9A1B9171`, R1 `8C2298D0`, R2 `4621EB56`. Sportbike: idle `09E1A907`, analog `876B39D3`, no discrete steer rows.

Steering blend: cars switch between the five discrete looping clips (idle = centre) with the table's 0.125 s transition; bikes, jetskis and boats play one clip at normalized time = `RuntimeAnimationParams +4` = (steer/45° + 1)/2: the Sportbike's 1.07 s clip runs full left → centre (its middle frame equals the idle pose) → full right.

**Census** (every driver seat, idle): 52 distinct clips, all decodable (51 wavelet, 1 interleaved: `4B4F5AE7`, a copy of `443366EE`). The most shared: `443366EE` 87 seats (CRX, W8 …), `448B2445` 79 (ESV …), `85D5785E` 75 (Phoenix …), `FC08B0BF` 63 (ambulance …); 122 seats fall to the default `9D886544`, 12 of them not `bIsRiderInvisible`. 7 driver seats' vehicles have no `VehicleAnimationSet`.

## Seat space

- The rider's root is the seat hardpoint (`SeatLink.Hardpoint`, a flag-0 HIER node: [hardpoints.md](hardpoints.md)) with an identity local ([vehicle_occupancy.md](vehicle_occupancy.md#the-seat)). Offline: the hardpoint's model-space rest pose from the vehicle Model's HIER (parent chain).
- **The seat clips move the body through `Bone_Root`'s translation** (track `FAEFB386`): W8 idle (0.016, 0.457, −0.273) against the reference (0, 1.065, −0.025); `Bone_Hips`' translation stays 0. `Bone_Root` is translation-locked, but the lock resets only its own model translation after the model sync ([skeleton.md](skeleton.md#writing-a-full-body-pose-static-contract)), so its children keep the animated position (inferred; matches the live note that the Root read the same at every cut while the hips moved). Offline: compose model space with the clip's Root translation; ignore the lock.
- Bones without a track keep their reference local ([animation_binding.md](animation_binding.md#binding)); the palm helpers (`FA761573` / `F450ED0D`) follow the hands. The 16 player outfits share these rest proportions ([skeleton.md](skeleton.md#bone-resolution)).

## Checks

- **Sportbike** (seat hardpoint at the model origin): idle palms (0.256, 0.885, 0.278) / (−0.245, 0.882, 0.275) vs the grip hardpoints `E68BCD4D` / `A99F98B3` at (±0.232, 0.890, 0.277).
- **W8** (seat hardpoint (0.42, 0.011, 0.226), identity rotation): idle palms (0.619, 0.775, 0.537) / (0.248, 0.800, 0.553), radius 0.186. The mesh wheel spans x 0.23–0.62 ([model_hier.md](model_hier.md#rules-for-the-toolset)), so the width matches; its box (y 0.68–1.03, z 0.47–0.81) puts the rim's centre about 7 cm higher and 10 cm further forward than the palms (if the box is the rim alone). The steer poses keep both palms on circles of radius 0.185–0.19 m whose centres move by ±4–5 cm.

- **Phoenix (racing)** (model `9F5A4DB7`, `seat_driver`), through the library's tables (`seat_clip`, [asset_library.md](../asset_library.md#animations)): idle `85D5785E`, steer L2 `F66BE91B`, L1 `4EDB2DC1`, R1 `5709E220`, R2 `B0E7C5A6`; its analog event resolves to the vehicle table's catch-all row (all wildcards: the default clip `9D886544`). The editor's seat preview shows the posed rider in it with both hands on the mesh wheel ([editor.md](../editor.md#animation-editor)). Offline vs live: the idle palms at t = 0 in seat space (0.199, 0.984, 0.3105) / (−0.170, 0.9795, 0.330) match the carrier's settled palms (0.199, 0.984, 0.311) / (−0.170, 0.979, 0.330) (2026-12-27 log) to 1 mm, so the controllers after the animation don't move the palms here; over the 2 s loop they move < 1 mm.
- Passenger seats (`seat_front_right` …) have their own idle rows; their steer events fall to wildcard action rows (no row names the seat), so only the driver steers.

## Offline vs runtime

- Same data: the carrier fits the settled centre (idle) pose; offline, the idle clip's pose (it moves < 1 mm over its loop).
- Not modelled offline: the controllers after the animation (priority 10 springs/oscillators on unread bones, look-at on the head, FaceFX on the face: [skeleton.md](skeleton.md#the-player-skeleton-live-dump-2026-12-20)), and Hand Fixup on riders (OPEN, [vehicle_steering.md](vehicle_steering.md#open)); the bike's palms already sit on the grips. All `InVehicle` rows share one PartitionMask (`1C36E1D9`): no layered upper-body clip on drivers.
- Vehicle pose at rest: the seat hardpoint from the HIER rest pose, not a live (suspension-moved) body bone.

## OPEN

- What plays on the centre event `2CF5015A` (no table row: inferred idle).
- The `MountedEquipment*` key columns' source (not filled by `RiderAnim_FillVehicleTableKey`).
- The 12 visible driver seats that fall to the default clip.
