// Character commands and the human physics actor (docs/reverse_engineering/
// player_input.md "Move path", human_physics.md "Movement intent").
#pragma once

#include <cstddef>
#include <cstdint>

#include "game/function.hpp"
#include "game/global.hpp"

namespace mc2vr::game {

// A character command (CharCmdQueue_Post's record, 0x18 bytes): the target
// handle, the command id, three floats (a vector) and an extra word.
struct CharCmd {
    uint32_t handle;  // +0x00 the target (a human's handle)
    uint32_t id;      // +0x04
    float v[3];       // +0x08
    uint32_t extra;   // +0x14 (command 3: the stance)
};
static_assert(sizeof(CharCmd) == 0x18 && offsetof(CharCmd, extra) == 0x14);

// The engine's command ids (HumanPhysics_ApplyCommand's switch: id - 2,
// table 0x00427214).
namespace char_cmd {
inline constexpr uint32_t kMove = 1, kFacing = 2, kStance = 3, kSprint = 5;
// Ours (the engine has no way to end a sprint but stopping or raising the
// weapon): clears the sprint flag. Applied by the reimplemented dispatch of
// HumanPhysics_ApplyCommand (reimpl/physics/human_commands.hpp); outside the
// engine's range, which its switch ignores.
inline constexpr uint32_t kSprintOff = 0x101;
}  // namespace char_cmd

// The human physics actor (fields read: human_physics.md).
namespace human_actor {
inline constexpr uintptr_t kHandle = 0x10;    // u32 the human's handle
inline constexpr uintptr_t kSprint = 0x15d;   // u8 the sprint flag (command 5 sets it)
inline constexpr uintptr_t kAnimDrivenMode = 0x1e0;  // u32 != 0: the animation-driven move (HumanPhysics_BeginAnimDrivenMove)
inline constexpr uintptr_t kForceGround = 0x224;     // u8: the pre-step's HumanPhysics_ForceGroundState branch
inline constexpr uintptr_t kProxy = 0x2b0;    // the character proxy (human_proxy)
inline constexpr uintptr_t kPhantom = 0x2b4;  // the phantom (human_phantom)
inline constexpr uintptr_t kFullRate = 0x419; // u8 exempt from the pre-step's half-rate throttle
inline constexpr uintptr_t kStepped = 0x7fc;  // u8 the pre-step ran this frame
}  // namespace human_actor

// The character proxy (game layout, human_physics.md "Objects").
namespace human_proxy {
inline constexpr uintptr_t kVelocity = 0x10;      // vec4: the velocity each pass's solve reads
inline constexpr uintptr_t kDisplacement = 0x20;  // vec4: the last pass's displacement
inline constexpr uintptr_t kOwner = 0xe0;         // the per-frame owner (human_owner), null outside the step
}  // namespace human_proxy

// The phantom: its world translation is the character's physics position.
namespace human_phantom {
inline constexpr uintptr_t kTranslation = 0xd0;  // vec4
}  // namespace human_phantom

// The per-frame owner (proxy +0xe0; HumanPhysics_BeginProxyStep builds it at the end of the
// pre-step, the post-step frees it).
namespace human_owner {
inline constexpr uintptr_t kRemaining = 0x3e0;  // f32 time left to integrate
inline constexpr uintptr_t kVelocity = 0x3f0;   // vec3: the solved velocity (the pre-step's, at set-up)
inline constexpr uintptr_t kPosition = 0x3fc;   // vec3: position + the pass's displacement
inline constexpr uintptr_t kGravity = 0x408;    // f32
inline constexpr uintptr_t kState = 0x40c;      // u32: 1 set up .. 5 clipped, 6 published
inline constexpr uintptr_t kPassCap = 0x410;    // u8
inline constexpr uintptr_t kPassCount = 0x411;  // u8
}  // namespace human_owner

// ---- HumanPhysics_FrameStep and its callees (human_physics.md "Frame step") ----

// A per-actor functor: a stack object whose first word is a game vtable
// (slot 1: the per-actor callback, or the job item for a batch pass).
struct HumanPhysicsFunctor {
    uintptr_t vtbl;
};
namespace human_physics_functor {
inline constexpr uintptr_t kPreStep = 0x00ba8fb4u;   // -> HumanPhysics_PreStep
inline constexpr uintptr_t kPostStep = 0x00ba8fbcu;  // -> HumanPhysics_PostStep
inline constexpr uintptr_t kIntegrate = 0x00ba8fc4u; // -> HumanPhysics_IntegrateProxy
inline constexpr uintptr_t kApplyCastResult = 0x00ba8fccu;  // -> HumanPhysics_ApplyCastResult
inline constexpr uintptr_t kBatchA = 0x00ba8fecu;    // the pass's first batch job
inline constexpr uintptr_t kBatchB = 0x00ba8ff4u;    // the pass's second batch job
}  // namespace human_physics_functor

// [DAT_0117404c] +0x23c: the hkpWorld; its critical-operations lock count
// (+0x84), "block executing" (+0x8c) and pending-operation count (+0x80).
using DAT_0117404c = Global<uint8_t *, 0x0117404cu>;
using DAT_0117405c = Global<uint32_t, 0x0117405cu>;
using DAT_01174060 = Global<uint32_t, 0x01174060u>;
using DAT_01174064 = Global<uint32_t, 0x01174064u>;

// InGameShellState_FramePipeline 0x004c984c, cdecl(dt).
inline constexpr Function<void(float dt)> HumanPhysics_FrameStep{"HumanPhysics_FrameStep", 0x00429be0u, {STK},
                                                                 Pops{0}};
inline constexpr Function<void()> HumanPhysics_UpdateFullRateFlags{"HumanPhysics_UpdateFullRateFlags", 0x00429fb0u};
// A VM thunk resolving to plain 0x005a1380 (role not read).
inline constexpr Function<void()> thunk_FUN_02562400{"thunk_FUN_02562400", 0x00429df0u};
inline constexpr Function<void(float dt, const HumanPhysicsFunctor *functor)> HumanPhysics_ForEachActor{
    "HumanPhysics_ForEachActor", 0x004296b0u, {STK, STK}};
inline constexpr Function<void(const HumanPhysicsFunctor *functor)> HumanPhysics_BatchPass{
    "HumanPhysics_BatchPass", 0x00429ae0u, {STK}};
// True once no actor has time left.
inline constexpr Function<bool()> HumanPhysics_PublishPass{"HumanPhysics_PublishPass", 0x00429e70u};
// hkpWorld pending operations (a VM thunk resolving to plain 0x0045d78e), ECX = the world.
inline constexpr Function<void(uint8_t *world)> thunk_FUN_02534210{"thunk_FUN_02534210", 0x008d6640u, {ECX}};
inline constexpr Function<void(uint32_t value)> FUN_0084af20{"FUN_0084af20", 0x0084af20u, {ESI}};

// HumanPhysics_ApplyCommand(actor, command): stdcall, ret 8. One call site,
// PhysicsActor_DispatchMessages 0x00404a16 (kind-1 actors: humans).
inline constexpr Function<void(uint8_t *actor, const CharCmd *cmd)> HumanPhysics_ApplyCommand{
    "HumanPhysics_ApplyCommand", 0x00426ee0u, {STK, STK}, Pops{8}};

}  // namespace mc2vr::game
