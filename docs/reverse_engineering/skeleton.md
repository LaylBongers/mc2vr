# Character skeleton & the writable pose

The game side of the full-body retarget ([../full_body.md](../full_body.md)). Mapped statically 2026-12-20; names, plates and tags are in Ghidra. Controller mechanism: [character_pose.md](character_pose.md#bone-controllers). Types: `src/game/animation.hpp`.

## Skeleton (Havok 5.5)

- The runtime Havok is 5.5.0: the animation packfiles are `Havok-5.5.0-r1` and the exe's runtime class tables match that layout; `Havok-4.5.0-b1` is one of the packfile versioning strings (3.0 … 5.5) ([animation_format.md](animation_format.md#census)). `hkaSkeleton` has no `hkReferencedObject` base: `{name, parentIndices (int16[], -1 = root), bones (hkaBone*[]), referencePose (hkQsTransform[], local), floatSlots, localFrames}`, each array `{ptr, count}`. The offsets come from the embedded class-member table (`g_hkaSkeleton_ClassMembers`) and match the code that reads them. `hkaBone` = `{const char *name, hkBool lockTranslation}`.
- **Bone names in the asset are hashes:** each `hkaBone` name is the 8-hex-digit string of `bone_name_hash` of the original name (`Bone_Head` → `"705c4508"`). The exe holds 13 original names: `Bone_Head`, `Bone_Hips`, `Bone_Spine2`, `Bone_Chest`, `Bone_{L,R}{Thigh,Shin,Bicep,Forearm}`. More were recovered by hashing candidates (below). Parse the hex (`game::hka_bone_name_hash`) to get the hash. The name map's keys are the hash values (static 2026-12-26: code looks it up with u32 hashes, the animations' track hashes and constants such as `Bone_RShoulder` in `HandFixup_Setup`). The dump's old round-trip hashed the hex strings instead, so its 0/116 says nothing; the dump now parses them.
- **Animations bind to bones by these hashes** when a clip starts, never by index, and a bone no track drives keeps its reference pose: [animation_binding.md](animation_binding.md). The skeleton is the Model's first N HIER nodes ([model_hier.md](model_hier.md#load)).
- **Reach:** the pose's `+0x00`, and the bone-name map's `+0x04` (the map is the first argument of `OnPose`). From the object: `BoneControllerRuntime` (object task `+0x118`) `+0xc` → `+0x30` = the pose record `{name map, published bones}`. `AnimSystem_UpdateTask` copies it to runtime `+0x78` each frame.
- **Name hash** (the map's keys, `Lti_LazyNameHash` `0x008244a0`, EDX = name): FNV-1a over `(signed char)c | 0x20`, seed `0x811c9dc5` (read from a runtime-patched slot that holds it statically), then one more round with `0x2a`; an empty name hashes to 0. Reimplemented as `game::bone_name_hash`; the dump checks it against the map for every bone.

## What a controller's pose holds

- `AnimSystem_PoseTask` starts the stack `hkaPose` at the **reference pose** (`Pose_SetToReferencePose`: local = reference, every bone model-dirty).
- **The animation is itself a controller.** `AnimPoseController` (vtable `AnimPoseController_vtbl`, priority **5**, type `0xad431bf0`) copies the sampled local pose of its animation source over every bone. In some states (two state-type hashes, or a flag) it also re-roots on one bone: that bone's local becomes identity, its children keep their model space, and its model pose is stored for the object.
- The list runs in ascending priority (`PrioList_InsertSorted`; the head is a sentinel, payload 0, key `0x7fffffff`). Stock priorities: 1, 5 (animation), 8 (`Object.PlayAnimation`'s controller), 10 (most `BoneCtrl*`), 15, 25 (`BodyBoneTracker`), 100, and several per instance. A controller above 5 sees the animated pose and can replace it.
- After the controllers: `Pose_SyncModelSpace`, which rebuilds every model-dirty bone as model[parent] · local, parents first. Then `AnimSystem_PublishBonePoses` writes each bone's **model-space** translation and rotation into the pose record's 0x20-byte records. The scale is dropped.

## Writing a full-body pose (static contract)

From `OnPose`, at a priority above every stock pose editor:

1. Write `local[i]` (parent-relative translation and rotation, scale 1) for every bone you drive.
2. Set `flags[i] = 0x2` (model dirty) on those bones **and all their descendants** (parents precede children, so one forward pass over `parentIndices` covers it). Bit `0x1` means the model is authoritative and the local is stale, so clear it.
3. Set `modelInSync` (`+0x28`) to 0.

Writing model space instead would need bit `0x1` and correct children, so use local. The head-hide controller (git history, `92c3bc8^:src/carrier/vr/head_hide.cpp`) used exactly steps 1–3, but with scale, which is dropped at publish. That rotation and translation edits reach skinning is inferred from the publish, not yet seen live ([character_pose.md](character_pose.md#open)).

**Locked translations.** Bones whose `hkaBone::lockTranslation` is set keep their reference translation: `Pose_EnforceSkeletonConstraintsModelSpace` (`0x008792b0`, reached indirectly) resets their model translation to parent × reference, keeping the rotation. In the player skeleton that's bones 0 and 3 (`Bone_Root`). Live (2026-12-20): a `Bone_Root` translation written from `OnPose` never showed; the body stood at full height on its reference spot. Bone 3's only children, `Bone_Hips` (4) and `Bone_Spine1` (17), are unlocked; the pose writer carries the Root's displacement in their local translations ([../full_body.md](../body_placement.md)).

The order question: `BodyBoneTracker` (25) samples 12 body bones from the pose (`BodyBones_Sample`). A pose writer above 25 hides the new pose from it; one below 25 can be overridden by later stock controllers (100, per-instance ones). The dump lists the player's actual controllers to decide this.

## The player skeleton (live dump, 2026-12-20)

116 bones: `pmc_hum_mattias`. **Other outfits and characters have other skeletons** (88–112 HIER nodes, `Bone_Head` at other indices: [player_models.md](player_models.md#skeletons-differ-per-outfit)), so the indices below hold for this skeleton only. The body solve finds its bones by hash ([Bone resolution](#bone-resolution)). Names: recovered ones as `Bone_*`, the rest by role from the hierarchy and rest positions. Model space: **Y up, origin at the feet, facing +Z, the character's left on +X**. The animation grounds the skeleton through bone 0's translation: (0, −0.06, 0) in the stock standing pose, so the visual ground is 6 cm below the character's origin. Rest height: hips 1.06 m, head bone 1.66 m, eyeballs 1.708 m.

- **Roots:** 1, 2 and 3 `Bone_Root` (at the hips, 1.06 m) are all children of 0. 0's other children, 99–115, sit at the origin: each carries one skinned LOD mesh slot of the model (the LOD1–3 heads and hair, the collar; [player_models.md](player_models.md#head-layout-pmc_hum_mattias)). Their hashes match `Bone_Hair1/2` (103/109) and `Bone_Head2/3/4` (106/110/115), but they are mesh carriers, not hair or head bones.
- **Legs:** 4 `Bone_Hips` (child of Root; the legs' parent) → L 9 `Bone_LThigh` → 10 `Bone_LShin` → 11 foot → 12 toe; R 13 → 14 → 15 → 16. Helpers under the hips: 5–8.
- **Spine:** 17 `Bone_Spine1` (child of Root, sibling of Hips) → 18 `Bone_Spine2` → 20 `Bone_Chest` → 25 `Bone_Neck` → 26 `Bone_Head`. Helpers: 19 (Spine2), 21–24 (chest: back and front gear).
- **Head:** face rig 27–52, lower-case FaceFX names (recovered by hash): 31/32 `bone_nose_left/right`, 34/35 `bone_cheek_left/right`, **36/37 `bone_eyeball_left/right`** (±0.03 m, 1.708 m, z +0.038), 39/40 `bone_eyebrow_left/right` (±0.04 m, 1.725 m, z +0.058), 43 `bone_jaw`; 53 above the head (1.88 m), 54 behind it. 27–54 are exactly `Bone_Head`'s descendants (from the model's HIER).
- **Arms** (L / R): 55 / 77 `Bone_{L,R}Shoulder` (the clavicle) → 57 / 79 `Bicep` → 58 / 80 `ForeArm` → 60 / 82 `Hand`. 56 / 78 is a helper under the shoulder; 59 / 81 a forearm twist bone (sibling of the hand); 61 / 83 a palm helper.
- **Fingers:** `Index1–3` 62–64 / 84–86, `Middle1–3` 65–67 / 87–89, `Pinky1–3` 68–70 / 90–92, `Ring1–3` 71–73 / 93–95, `Thumb1–3` 74–76 / 96–98.
- **SMPL-H 22-joint map** ([../egoposer.md](../egoposer.md); indices of this skeleton, by role in `body_retarget::Bones::joint`): pelvis → 3 Root (the parent of both the legs and the spine, as SMPL's pelvis is); hips → 9 / 13; knees → 10 / 14; ankles → 11 / 15; feet → 12 / 16; spine1–3 → 17 / 18 / 20; neck → 25; head → 26; collars → 55 / 77; shoulders → 57 / 79; elbows → 58 / 80; wrists → 60 / 82. Bone 4 `Bone_Hips` has no SMPL counterpart (it stays at rest relative to Root); the fingers come from the controllers, not EgoPoser.
- **The player's controllers, in order:** 5 `AnimPoseController`; twelve at 10: ten × vtable `0x00bcd270` (a fixed 60 Hz spring step, likely secondary motion on the gear and helper bones) and two × `0x00bcd2b8` (a sine-driven oscillation, e.g. breathing); 25 `BodyBoneTracker`; 100 `FaceFxController` (FaceFX facial animation, the face bones only). The target bones of the 10s weren't read.
- **Pose writer priority: 20.** That's after the 10s, so no procedural motion moves the tracked head or hands, and before 25, so `BodyBoneTracker` samples our pose (12 bones the ragdoll, kind 12, starts its velocities from when it activates; not hit bodies: bullets hit a living human's capsule, [ai_aim.md](ai_aim.md#what-shots-hit)). FaceFX at 100 only moves the face, which the first-person view is to hide ([../head_hiding.md](../head_hiding.md)). The cost: the gear jiggle at 10 reacts to the pre-override pose; revisit if it lags visibly.
- **The pose writer (built 2026-12-20, `hooks/body_controller.cpp`, [../full_body.md](../body_retarget.md)):** writes the Root's subtree (here 3–98) per the contract above; the bones above the Root and the LOD mesh carriers under bone 0 (here 0–2, 99–115) keep the animation's values. It takes any skeleton whose bones resolve ([Bone resolution](#bone-resolution)).
  - Needs the live run: that the edits reach the mesh the same frame; that the Root's reference pose and our Root translation land the body on the ground; whether bones 0–2 carry root motion that our Root write now counters; where weapons attach (if a weapon follows an attachment bone under 0, it stays where the animated hand was).
- World: the pose-store record places model space (the character's yaw is about the world's Y). The world is Y-up as well.

## Bone resolution

`body_retarget::resolve_bones`, once per skeleton (`body: skeleton … bones: …` log line). All 16 player models resolve, by hash, with no fallback (checked offline against vz.wad's HIER, 2026-12-25).

- **Named bones, by `bone_name_hash` of the name:** `Bone_{Root,Hips,Spine1,Spine2,Chest,Neck,Head}`, `bone_eyeball_{left,right}`, `Bone_{L,R}{Thigh,Shin,Shoulder,Bicep,ForeArm,Hand,Middle1}`.
- **Unrecovered names, by raw hash** (the same in all 16 skeletons): foot `1226f58d` / `3120671b`, toe `901f6d22` / `97234644`, palm helper `fa761573` / `f450ed0d` (L / R). If one is absent, the hierarchy is used instead: the shin's only child, the foot's only child, the hand's only leaf child (logged as `hierarchy fallback`, a bit per bone).
- Then the chains are checked as the solve walks them: Hips and Spine1 under Root, Spine1 → … → Head, the eyes under Head, Hips → Thigh → Shin → foot → toe, Chest → Shoulder → Bicep → ForeArm → Hand → Middle1 / palm. A bone that is missing, not unique or misplaced is a logged error naming it (`body: ERROR … don't resolve`; standing in first person, `body: FATAL`).
- The skeleton comes from the live `hkaSkeleton` (names, parents, reference pose), never from a table: HIER index = Havok bone index is verified for `pmc_hum_mattias` only.
- Every player model has the same rest proportions (hips 1.065 m, head bone 1.658 m, eyes 1.708 m, feet 0.119 m); only the helper, face and gear bones differ.

## IK and physics (cheap checks)

- **Havok Behavior** (`hkbHandIkModifier`, `hkbFootIkModifier`, `hkbLookAtModifier`, …) exists only as class-name strings. There is no RTTI or vtable for any `hkb` class, so it isn't usable code.
- **Usable Havok IK code:** `hkaTwoJointsIkSolver_Solve` (`0x00886490`, timer string `LtTWOJOINTSOLVER`, called by `FUN_00746320` (five times) and `FUN_009efdf0`). `hkaFootPlacementIkSolver`, `hkaSkeletonMapper` and `hkaRagdollInstance` have RTTI. The solver's argument layout hasn't been read; our own analytic two-bone IK is the simpler fallback.
- **Hit bodies:** a living human has none: bullets hit the stance capsule ([ai_aim.md](ai_aim.md#what-shots-hit)). **Ragdoll following the pose:** not resolved. `BodyBones_Sample` is called only from `BodyBoneTracker_OnPose`, so it reads the controller pose at priority 25. The controller with type `0x045cf1fb` (vtable `0x00bcd5e8`, `OnPose` `FUN_006380c0`, priority 10, built in the runtime constructor next to `g_CompType_PhysicsActor`) is the likely `BoneCtrlPhysicsActor`; it wasn't read.

## Live dump

`debug_skeleton_dump=on` (`src/carrier/debug/skeleton_dump.cpp`): a one-shot bone controller (priority 1000) attached to the on-foot camera's target. It logs `skel:` lines: the controller list (vtable, priority), the skeleton counts, and per bone the index, parent, name, hash with a map round-trip check, lockTranslation, the reference local T/Q/S, the reference model T, the current local T/Q and the flags. Then it logs the world pose and the controller removes itself.

## OPEN

- The target bones of the priority-10 controllers (`0x00bcd270` ×10, `0x00bcd2b8` ×2).
- Live-confirm the bone resolution on another outfit (its `body: skeleton … bones:` line against [player_models.md](player_models.md#skeletons-differ-per-outfit)).
- Live-confirm that the pose writer's edits move the rendered mesh and the published records the same frame.
- Ragdoll vs pose (above).
