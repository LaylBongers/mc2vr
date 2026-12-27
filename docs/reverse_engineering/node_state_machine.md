# Node state machine (the Model's STAM chunk)

A per-node state machine carried by the Model: damage variants of vehicle and prop parts (show/hide mesh nodes, effects, detaching parts). 1,344 of 3,007 stock Models have one. Static + from the data, 2026-12-26. Plates: `NodeStateMachine_RegisterCommands` (command table, names recovered by hash), `NodeStateMachine_ReadStam`, `NodeStateMachine_InitVisibility`, `NodeVisibility_Propagate`, the `NodeStateCmd_*` labels. Doors that use it: [vehicle_doors.md](vehicle_doors.md).

## Format

- `INFO {?, SWIT count, NODE count}`, `SWIT` (u32 node hashes: the **switchable** nodes), then per state-machine node `NODE {node hash, state count}`, its states `STAT {name hash}`, each with handlers `CHDR {event Enter 9DA97065 | Exit DB41017D, length}` + `CEXE` byte code (1 = push u32, 2 = call command hash, 3 = end). Arguments are pushed first, the node usually last.
- Every node reference is a **name hash**, resolved through the Model's sorted hash index: STAM survives HIER renumbering.
- W8 (`9C318A56`): 38 switchable nodes (the panel/door/hood/trunk mesh bones and the light/damage mesh hardpoints), 18 machines (doors, hood, trunk, bumpers, lights, the body). States `InitState` → `PristineState` → `DanglingState` → `DetachState` → `GoneState` (names recovered).

## Commands

| Hash | Name | Arguments (pushed order) / effect |
|---|---|---|
| `9228E8A2` | show | node: sets its switch bit (`+0x1a0`) if the node is switchable (`+0x11c`), then re-propagates visibility |
| `07EAD185` | hide | node: clears the switch bit |
| `9B31491A` | SetState | state, node |
| `E1142510` | (name unrecovered) | target state, event hash, node: target ≠ 0 arms that **predeclared** transition, 0 disarms every transition of the node on that event (`NodeStateMachine_SetTransitionEnabled`, runtime `0x02508ae0`: a bit per entry of the machine's `{node, event, state}` table). Events seen `1ED7AD78`, `3D0D4C99`, `C6507EE1` |
| `C20AB66F` | (name unrecovered) | node, looked up as a **skeleton bone**: `NodeVisibility_SetRootNode` (runtime `0x024f62c0`): the object draws only that bone's subtree, re-rooted (record `+0x2a4`). Used by debris objects in `DetachState` ([vehicle_doors.md](vehicle_doors.md#breaking-off)) |
| `C6E8AFA8` | CreateObject | 1, node B, template ref, state, node A: spawns the template at the owner × bone pose, links it to the owner, then the rest of the handler runs **on the spawned object** ([vehicle_doors.md](vehicle_doors.md#breaking-off)) |
| `3347914F` / `687C78C5` | StartEmitter / StopEmitter | effect hash, node |
| `2C210BFD` / `842AE03E` | EnableConstraint / DisableConstraint | node (the PHY2 constraint on that bone) |
| others | StartAnim, StopAnim (no-op), SendMessage, SendDamage, StartTimer, StopTimer, Kill | |

- **Emitter hardpoints:** the vehicles' unexplained hardpoints are effect points of their own STAM: `A40B15D4` (60 models, under the hood mesh-bone, front: the hood smoke `C6666A25`) and `C88A3631` (55 models, under the second root, low centre: the destroyed-state effects). No TDB field or code constant names them; only the Model's byte code does.

## Visibility

- Per object, in its pose record ([pose_records.md](pose_records.md#layout-the-parts-read-so-far)), three node bitsets: effective visible (`+0x14`), switchable (`+0x11c`, from SWIT), switch on (`+0x1a0`); `+0x2a4` a root node (debris objects). `NodeVisibility_Propagate` walks the HIER tree (first child / next sibling): visible = parent visible and (not switchable or switched on). Hiding a node hides its subtree. Nodes not in SWIT are always on.
- This feeds the scene draw's per-node byte (`inst+0x2a8`, [object_visibility.md](object_visibility.md#segm-loop)); the copy between the two wasn't traced.
- **Idiom for runtime part visibility:** a mesh node in SWIT, switched by show/hide from a state. That is how a model would carry, e.g., a stock wheel mesh hidden while the VR wheel shows: a state machine node whose state the code sets (OPEN: a code path to set a node's state from outside the byte code, e.g. a message).

## OPEN

- The names of `E1142510` and `C20AB66F`; where the predeclared transition table comes from (the definition `+0x18`, not read).
- What drives transitions from outside (NodeHealth damage → events; `SendMessage` targets), and whether code can post an event to a node.
- The link from the `+0x14` bitset to `inst+0x2a8`.
