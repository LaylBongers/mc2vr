# Vehicle doors: articulated and detachable parts

How a car door swings, breaks loose and falls off: the engine's pattern for an articulated, detachable vehicle part. Static + from the data, 2026-12-26 (W8 `9C318A56`, template `800085CF`). Plates: `Door_RegisterFields`, `BoneCtrlDoor_Ctor`, `Door_ApplyOpenCloseRequest`, `AnimPoseController_OnAnimEvent`, `thunk_FUN_033b0000`, `NodeStateCmd_CreateObject`, `NodeVisibility_SetRootNode`, `Model_ReadPhy2Chunk`, `Model_SetPhysicsData`. Node kinds: [hardpoints.md](hardpoints.md#vehicles-moving-parts-are-bones-attach-points-are-hardpoints). State machine: [node_state_machine.md](node_state_machine.md).

## The parts

- **A door is a skeleton bone** (W8: four door bones, plus hood, trunk, bumpers as panel bones), each the parent of two mesh nodes: the attached mesh and the loose mesh. The mesh nodes are switchable (STAM SWIT).
- **Swing:** the template's `Door` row (TYPE Rotating | Sliding, DoorBoneName, axisOfRotation, OpenAngle °, TimeToOpen / TimeToClose; `DoorCoupling` pairs doors) → `g_Rel_Door` → one `BoneCtrlDoor` controller per door (type `78CF19B9`), built with the other bone controllers. W8: ±60° about Y in 0.2–0.36 s.
- **Open / close requests** (static 2026-12-26): a message `{op 0 open | 1 close, vehicle, door name, 0}` posted (thunk `0x004e5890` → `0x004e5c12`) to one of the anim system's request queues (`0x014b6e4c`), drained each frame by `thunk_FUN_033b0000` (never patched; mutated native code at `0x033b0000`, readable) into `Door_ApplyOpenCloseRequest`, which steps the door controllers named so (state in `+0x48` bits 1–3: 2 closed → 3 opening on open, 0 open → 1 closing on close; DoorCoupling followed).
- **Who opens them:** the **get-in / get-out animations**: their `OpenDoor` (`E3086E2D`) / `CloseDoor` (`ABE658CB`) events (names recovered by hash) reach `AnimPoseController_OnAnimEvent` on the rider, which posts the request for the rider's vehicle with the door named by the rider's current entrance record (`EntranceParameters.DoorName`). Also Lua `Vehicle.OpenDoor(handle, door)` / `CloseDoor`.
- **Physics:** PHY2 hinges (below); template `BoneCtrlPhysicsActor` couples bones to bodies.

## Physics (PHY2)

From the W8's data, 2026-12-26 (layout inferred from values; the consumer, `Model_SetPhysicsData` → fixup `0x025075b0`, wasn't read). Offsets inside PHY2 are relative to the chunk; the records start at 0x30 + packfile size.
- Header `{0x39, model hash, part count, body count, EEEE-record count, constraint count, 2 more counts, packfile size, 0, 0, 0}`, then a Havok packfile (`Havok-5.5.0-r1`) holding **only shapes** (`hkpConvexVerticesShape`, `hkpMoppBvTreeShape` + `hkpMoppCode`, `WpMeshShape16`). Bodies and constraints are Pandemic's own records:
- **Parts** `AAAAAAAA … BBBBBBBB` (0x44): `{pos3, quat4, node hash, node index, body*, constraint*, parent part*, shape refs}` (−1 = none). W8: 45 parts on bones and hardpoints (lights and panels on hardpoints too).
- **Bodies** `CCCCCCCC … DDDDDDDD` (0x6c): inertia 3×3, centre of mass, mass (W8 door 51 kg), six 0.3 coefficients, flags. W8: 10 (car body, 4 doors, hood, trunk, 3 more).
- **Constraints** `AAAABBBB … AAAACCCC` (0x114): `{parent part* (all: the body part, node 3), type 4, pivot xyz in the child's frame, …, +0x5c limits on, +0x60 max angle (degrees), +0x64 min angle, +0x68 hinge axis, +0x74 zero-angle axis}`; the child is the part pointing at it. W8: 4 doors (nodes 17, 20, 30, 33: axis ±Y, 0–75°, pivot at the bone), hood (node 23: axis +X, 75°), trunk (node 14: axis −X, 0–65°, pivot (0, −0.015, −0.092)). A **limited hinge**; no break threshold: breaking is the STAM's `DisableConstraint`. (The `Door` row's OpenAngle 60° is the animated swing; 75° the loose swing.)

## Breaking off

From the W8's STAM (byte code read from the data; handler bodies partly in `.securom`):
1. `PristineState`: show the attached mesh, arm transitions (`E1142510`) on damage events.
2. `DanglingState` (enter): show the attached mesh; exit: `DisableConstraint` on the door bone (the hinge lets go).
3. Breaking (from the dangling state): `CreateObject(1, mesh node, template 6A5C2678, DetachState, door bone)` spawns a new object of that template at the door's pose, linked to the car, starts its state machine in `DetachState`, and the handler continues on it. The debris's `DetachState` runs `C20AB66F` on the door bone = `NodeVisibility_SetRootNode`: the debris draws only the door's subtree, re-rooted on that bone, and shows the loose mesh.
4. `GoneState`: the car hides its door (`hide` on the door's mesh nodes).
- Health per part: `NodeHealth` rows under the same names.

## The pattern for our interactables

- Moving part = a bone, driven by a bone controller (doors: `BoneCtrlDoor`; turrets, wheels: their own controllers), with hardpoints under it for grips and attach points.
- Runtime look changes = switchable mesh nodes under that bone, flipped by STAM show/hide.
- Physical parts = PHY2 bodies/constraints on bones; breaking = DisableConstraint + detach + a spawned debris object.

## OPEN

- Template `6A5C2678` (not a `0x8000xxxx` id: resolved by `Template_FindByNameHash`) and how the debris gets the car's model.
- The PHY2 fixup (`0x025075b0`) and the EEEE records' role.
- Whether the door controller survives detachment (the car keeps the bone; the debris draws it).
