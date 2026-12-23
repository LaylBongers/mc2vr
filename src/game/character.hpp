// Character commands and the human physics actor (docs/reverse_engineering/
// player_input.md "Move path", human_physics.md "Movement intent").
#pragma once

#include <cstddef>
#include <cstdint>

#include "game/function.hpp"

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
inline constexpr uintptr_t kHandle = 0x10;  // u32 the human's handle
inline constexpr uintptr_t kSprint = 0x15d; // u8 the sprint flag (command 5 sets it)
}  // namespace human_actor

// HumanPhysics_ApplyCommand(actor, command): stdcall, ret 8. One call site,
// PhysicsActor_DispatchMessages 0x00404a16 (kind-1 actors: humans).
inline constexpr Function<void(uint8_t *actor, const CharCmd *cmd)> HumanPhysics_ApplyCommand{
    "HumanPhysics_ApplyCommand", 0x00426ee0u, {STK, STK}, Pops{8}};

}  // namespace mc2vr::game
