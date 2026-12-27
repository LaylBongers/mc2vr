# Pose records: which objects have one

The per-object pose record (`PoseStore_GetOwnerObject`) is what code-side bone and hardpoint lookups read. Static, 2026-12-26. Plates: `CameraObject_Update`, `PoseStore_SetOwnerObject`, `PoseStore_GetOwnerObject`, `NodeVisibility_SetRootNode`. Lookups: [hardpoints.md](hardpoints.md#runtime-lookup), [weapon_attachment.md](weapon_attachment.md#hardpoints).

## Creation

- `CameraObject_Update` builds an object's render instance once its Model resource is loaded (registry state 2 or 4):
  - an object with a **TinyGeometryObject** component (store `0x017bb458`) gets the light 0x1f0 instance and **no pose record**;
  - **every other object with a model** gets a `RenderObject` (0x3c0) and, if it has no pose record yet, a 0x2a8-byte one built from the Model's skeleton (model `+0x98`), with the reference pose published, stored at instance `+0x1e4` and registered with `PoseStore_SetOwnerObject` (thunk `0x00649ee0` → `0x024fe810`, mutated native: store `0x00df8cc4` record `+0x30`). Then the STAM state machine starts, if the Model has one.
- No animation or bone-controller component is needed. A `ModelName`-only prop (template `800075E3`: the gun panels, and the carrier's steering wheel before 2026-12-27) gets one as soon as its model streams in; `Object_GetHardpointWorldMatrix` then works on it, with full hardpoint-parent chains. Before that (model not yet loaded) there is no record and lookups fail.
- Animated objects add a `BoneControllerRuntime` (from an `AnimationResponse` component on spawn, its handler `FUN_00668eb0`, or lazily from `BoneControllerRuntime_AddController`); it reads the same record (`AnimSystem_UpdateTask`).

## Layout (the parts read so far)

`+0` the skeleton's name map (its `+8` = the Model), `+4` published bones (0x20 each), `+0xc` serial, `+0xd` changed, `+0x14` / `+0x11c` / `+0x1a0` the node visibility bitsets ([node_state_machine.md](node_state_machine.md#visibility)), `+0x2a4` the root node (0 normally; a debris object re-rooted on its part: `NodeVisibility_SetRootNode`).
