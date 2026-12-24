// The physical crouch (docs/room_scale.md "Height and capsule"): the VR
// player's head height picks the character's stance capsule, through the
// engine's own stance request.
//
// NPC aim (docs/reverse_engineering/ai_aim.md): NPCs aim at a human's feet +
// a height picked by its action state (1.6 m, 1.0 m crouched); the capsule
// isn't read. aim_height makes the player's follow the head continuously:
// the stock 1.6 m is the head's base (eyes 1.708 m, head bone 1.66 m).
//
// The engine: HumanPhysicsActor_UpdateStance (reimplemented,
// reimpl/physics/stance.hpp) applies the requested stance (+0x158: 0 stand,
// 1 crouch, 2 an action state's) while on the ground, through the
// penetration-checked HumanPhysics_TrySetStance, and retries every frame
// while blocked ("can't stand up here"). The crouch capsule keeps the feet
// (the phantom origin) and lowers the top (1.8 m -> 1.35 m by default); the
// crouched stance caps the speed tier at walk.
//
// VR (bullets hit the stance capsule, ai_aim.md "What shots hit", so the
// capsule is the cover that counts): while the tracked body is live, the base
// game's two capsules, standing / crouch (slots 0 / 1, 1.80 / 1.10 m in the
// data, read from the live shapes): crouch once the crouch capsule holds the
// head (its top above the eyes + kHeadAboveEyes) kHysteresis inside, standing
// as soon as the head passes its top. The crouch is the stock request 1, with
// the stock walk cap. Below kNoSprintBelow eye height the sprint ends through
// the sprint toggle's own path (controls::end_sprint) and stays off until the
// next click. The stock request 2 passes, and the request field itself is
// left alone, so the engine's state stays its own and returns when VR stops
// deciding.
#pragma once

#include <cstdint>

namespace mc2vr::crouch {

// What the stance update applies for the VR player: the capsule slot and the
// request the engine sees (the on-ground state's +0x18).
struct Stance {
    uint32_t shape = 0;
    uint32_t request = 0;
    bool vr = false;  // VR decided (else the stock request, shape = its slot)
};

// HumanPhysicsActor_UpdateStance, for the VR player's actor (human = its
// handle), update thread. tops = the capsule heights of slots 0..1 (0 = no
// usable shape). Also samples the head height for aim_height, and ends the
// sprint when crouching.
Stance stance(uint32_t human, uint32_t stock, const float tops[2]);

// AiTrack_SetPose (reimpl/ai/track_pose.hpp), any thread: for the VR player
// as an AI's target, *height = the aim height above the feet from the head
// (the eye height in character space − kAimBelowEyes, at least the stock
// 0.3 m), so NPCs aim lower as the player physically ducks, at the stock
// 1.6 m standing. Leaves *height (the action state's) otherwise.
void aim_height(uint32_t handle, float *height);

// What the update did for the VR player's actor (observation, the report).
struct StanceUpdate {
    uint32_t stock = 0;      // +0x158
    uint32_t request = 0;    // the request applied
    uint32_t shape = 0;      // the slot wanted
    bool on_ground = false;  // the request is only applied on the ground
    bool tried = false;      // a switch was attempted
    bool switched = false;   // ... and fitted
    bool once = false;       // the one-shot switch (+0x240) ran
    uint32_t once_index = 0;
    bool once_check = false;
    bool force_stand = false;  // +0x236 ran
    uint32_t bone_pose = 0;    // +0x1a0 (1 / 2) ran
    uint32_t stance = 0;       // +0x414 after the update
    float speeds[3] = {};      // the on-ground state's walk speed per request (+0x1c)
};
void on_stance_update(const StanceUpdate &u);

// 10 s window report (render_dump's poller).
void report_window();

}  // namespace mc2vr::crouch
