// HumanPhysicsActor_UpdateStance (0x004269a0) — reimplementation.
//
// STATUS: transcribed (2026-12-24) from the disassembly; not live-verified yet.
// Ghidra plate: HumanPhysicsActor_UpdateStance. Notes: docs/reverse_engineering/
// human_physics.md "Stances", docs/room_scale.md "Height and capsule".
// Original: HumanPhysicsActor_vtbl +0xd0, thiscall(actor, unused), ret 4;
// every human physics actor, every frame (FUN_00403c20).
// Entry: game::HumanPhysicsActor_UpdateStance (hooks/reimpl.cpp).
//
// The actor's stance upkeep, in order:
//   1. On the ground (+0x170 == 0), when the requested stance (+0x158: 0, 1, 2;
//      other values 0) differs from the applied one (the on-ground state's
//      +0x18): HumanPhysics_TrySetStance with the penetration check; when it
//      fits, the applied request and the state's walk speed for it
//      (hkpCharacterStateOnGround_SetSpeed from +0x1c[request]). When it
//      doesn't, nothing changes: retried next frame.
//   2. The one-shot switch (+0x240: index +0x244, check +0x248), cleared.
//   3. The one-shot stand-up (+0x236, cleared): checked; when it fits, the
//      character state is reset to on-ground (HumanPhysics_BuildCharacterInput
//      at dt 0.01, hkpCharacterContext_SetState(0)).
//   4. The bone capsule (+0x1a0: 1 builds stance 6 from the pose, else back
//      to standing), cleared.
//   5. PhysicsActor_UpdatePhantomAabb.
//
// VR: for the VR player's actor, step 1's request comes from the head
// (vr/crouch.hpp: stand / crouch once the crouch capsule, read from the live
// shape, holds the head; the field +0x158 is left alone), and the update is
// reported to vr/crouch.
//
// Calls (original): HumanPhysics_TrySetStance, hkpCharacterStateOnGround_SetSpeed,
// HumanPhysics_BuildCharacterInput, hkpCharacterContext_SetState,
// HumanPhysics_EnterBoneCapsuleStance, HumanPhysics_ExitBoneCapsuleStance, PhysicsActor_UpdatePhantomAabb.
// Writes: the on-ground state's +0x18; +0x240, +0x236, +0x1a0 (cleared).
#pragma once

#include <cstdint>

namespace mc2vr::reimpl {

void HumanPhysicsActor_UpdateStance(uint8_t *actor, float unused);

}  // namespace mc2vr::reimpl
