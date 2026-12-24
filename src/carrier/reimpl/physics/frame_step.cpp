// HumanPhysics_FrameStep — see frame_step.hpp.

#include "reimpl/physics/frame_step.hpp"

#include <cstdint>
#include <cstring>

#include "debug/gameplay_census.hpp"
#include "game/character.hpp"
#include "reimpl/physics/human_commands.hpp"
#include "vr/room_scale.hpp"

namespace mc2vr::reimpl {

namespace {

constexpr float kMinStep = 0.0001f;  // 0x00b977f8
constexpr int kMaxPasses = 5;
// The room-scale phase's pass cap (the player's owner), and the loop's extra
// passes while it runs.
constexpr uint8_t kRoomPasses = 2;
constexpr float kTimeEpsilon = 1.1920929e-07f;  // 0x00bea7f8

// The hkpWorld ([DAT_0117404c] +0x23c).
uint8_t *physics_world() { return *reinterpret_cast<uint8_t *const *>(game::DAT_0117404c::get() + 0x23c); }

// hkpWorld::lockCriticalOperations.
void lock_world()
{
    uint8_t *world = physics_world();
    *reinterpret_cast<volatile int32_t *>(world + 0x84) += 1;
}

// hkpWorld::unlockAndAttemptToExecutePendingOperations.
void unlock_world()
{
    uint8_t *world = physics_world();
    volatile int32_t &locks = *reinterpret_cast<volatile int32_t *>(world + 0x84);
    locks = locks - 1;
    if (locks == 0 && *reinterpret_cast<volatile uint8_t *>(world + 0x8c) == 0 &&
        *reinterpret_cast<volatile int32_t *>(world + 0x80) != 0) {
        game::thunk_FUN_02534210(world);
    }
}

// One functor run over all actors, inside the world lock.
void for_each_actor(float dt, uintptr_t vtbl)
{
    lock_world();
    const game::HumanPhysicsFunctor functor{vtbl};
    game::HumanPhysics_ForEachActor(dt, &functor);
    unlock_world();
}

template <typename T>
T &at(uint8_t *base, uintptr_t off)
{
    return *reinterpret_cast<T *>(base + off);
}

uint8_t *owner_of(uint8_t *actor)
{
    uint8_t *proxy = at<uint8_t *>(actor, game::human_actor::kProxy);
    return proxy != nullptr ? at<uint8_t *>(proxy, game::human_proxy::kOwner) : nullptr;
}

float *phantom_translation(uint8_t *actor)
{
    uint8_t *phantom = at<uint8_t *>(actor, game::human_actor::kPhantom);
    return phantom != nullptr ? &at<float>(phantom, game::human_phantom::kTranslation) : nullptr;
}

// The time test (0x0042cb90's body at 0x0042cb96): the owner has no time
// left, or no passes.
bool owner_finished(uint8_t *owner)
{
    namespace o = game::human_owner;
    return !(at<float>(owner, o::kRemaining) > kTimeEpsilon) || at<uint8_t>(owner, o::kPassCount) >= at<uint8_t>(owner, o::kPassCap);
}

// The engine allows a room-scale phase for the actor this frame: stepped,
// its owner fresh from the pre-step, and the engine not moving it itself
// (the animation-driven move, the forced ground state).
bool can_move(uint8_t *actor)
{
    if (actor == nullptr || actor[game::human_actor::kStepped] == 0) return false;
    uint8_t *owner = owner_of(actor);
    if (owner == nullptr || at<uint32_t>(owner, game::human_owner::kState) != 1) return false;
    if (phantom_translation(actor) == nullptr) return false;
    return at<uint32_t>(actor, game::human_actor::kAnimDrivenMode) == 0 &&
           actor[game::human_actor::kForceGround] == 0;
}

// The room-scale phase (docs/room_scale.md "Where it goes"): the player's
// owner first integrates the room-scale displacement alone (velocity d / t,
// no gravity, kRoomPasses), through the same passes as every actor; when it
// is done, the owner is re-armed with the pre-step's velocity, gravity, time
// and pass cap, and the stock passes run from where it got to. The velocity
// the post-step hands on is the stock passes' solve, never the phase's.
struct RoomPhase {
    bool active = false;    // set up, not yet finished
    uint8_t *actor = nullptr, *proxy = nullptr, *owner = nullptr;
    float velocity[4] = {};    // proxy +0x10, the pre-step's
    float owner_velocity[3] = {};
    float gravity = 0;
    float time = 0;
    uint8_t cap = 0;
    float p0[3] = {};
};

RoomPhase begin_room_phase(uint8_t *actor, const room_scale::Request &req)
{
    namespace o = game::human_owner;
    RoomPhase r;
    if (!req.move) return r;
    r.actor = actor;
    r.proxy = at<uint8_t *>(actor, game::human_actor::kProxy);
    r.owner = owner_of(actor);
    r.time = at<float>(r.owner, o::kRemaining);
    if (!(r.time > kTimeEpsilon)) return r;
    float *v = &at<float>(r.proxy, game::human_proxy::kVelocity);
    float *ov = &at<float>(r.owner, o::kVelocity);
    std::memcpy(r.velocity, v, sizeof r.velocity);
    std::memcpy(r.owner_velocity, ov, sizeof r.owner_velocity);
    r.gravity = at<float>(r.owner, o::kGravity);
    r.cap = at<uint8_t>(r.owner, o::kPassCap);
    std::memcpy(r.p0, phantom_translation(actor), sizeof r.p0);

    const float room[4] = {req.d.x / r.time, 0.0f, req.d.z / r.time, 0.0f};
    std::memcpy(v, room, sizeof room);
    std::memcpy(ov, room, 3 * sizeof(float));
    at<float>(r.owner, o::kGravity) = 0.0f;
    at<uint8_t>(r.owner, o::kPassCap) = kRoomPasses;
    r.active = true;
    return r;
}

// Ends the phase: measures it, restores the pre-step's velocity, gravity and
// cap, and with rearm hands the owner its time again for the stock passes.
void end_room_phase(RoomPhase &r, bool rearm)
{
    namespace o = game::human_owner;
    r.active = false;
    const float *p = phantom_translation(r.actor);
    room_scale::on_room_moved({p[0] - r.p0[0], 0.0f, p[2] - r.p0[2]});
    std::memcpy(&at<float>(r.proxy, game::human_proxy::kVelocity), r.velocity, sizeof r.velocity);
    std::memcpy(&at<float>(r.owner, o::kVelocity), r.owner_velocity, sizeof r.owner_velocity);
    at<float>(r.owner, o::kGravity) = r.gravity;
    at<uint8_t>(r.owner, o::kPassCap) = r.cap;
    if (rearm) {
        // As after a pass with time left: published (state 6), time and
        // passes for the stock velocity.
        at<float>(r.owner, o::kRemaining) = r.time;
        at<uint8_t>(r.owner, o::kPassCount) = 0;
    }
}

// After a publish pass: the phase's last pass was published (state 6, no
// time or passes left), so the stock passes start. True when re-armed.
bool advance_room_phase(RoomPhase &r)
{
    if (!r.active || at<uint32_t>(r.owner, game::human_owner::kState) != 6 || !owner_finished(r.owner)) return false;
    end_room_phase(r, true);
    return true;
}

}  // namespace

void HumanPhysics_FrameStep(float dt)
{
    namespace fn = game::human_physics_functor;
    gameplay_census::on_physics_step();  // debug tap
    if (kMinStep > dt) return;  // comiss + ja: an unordered dt steps

    game::HumanPhysics_UpdateFullRateFlags();
    game::thunk_FUN_02562400();
    for_each_actor(dt, fn::kPreStep);
    uint8_t *player = player_actor();
    RoomPhase room = begin_room_phase(player, room_scale::on_pre_step(player, dt, can_move(player)));

    int passes = 0;
    const int max_passes = kMaxPasses + (room.active ? kRoomPasses : 0);
    for (;;) {
        bool done = game::HumanPhysics_PublishPass();
        if (advance_room_phase(room)) done = false;
        if (done || passes >= max_passes) break;
        lock_world();
        const game::HumanPhysicsFunctor batch_a{fn::kBatchA};
        game::HumanPhysics_BatchPass(&batch_a);
        const game::HumanPhysicsFunctor integrate{fn::kIntegrate};
        game::HumanPhysics_ForEachActor(dt, &integrate);
        const game::HumanPhysicsFunctor batch_b{fn::kBatchB};
        game::HumanPhysics_BatchPass(&batch_b);
        const game::HumanPhysicsFunctor apply{fn::kApplyCastResult};
        game::HumanPhysics_ForEachActor(dt, &apply);
        unlock_world();
        passes++;
    }
    if (room.active) end_room_phase(room, false);  // the loop ran out first: still restore
    room_scale::on_passes(player, passes);

    for_each_actor(dt, fn::kPostStep);
    room_scale::on_post_step(player);

    if (game::DAT_01174060::get() != 0) {
        game::FUN_0084af20(game::DAT_0117405c::get());
        game::DAT_0117405c::set(0);
        game::DAT_01174064::set(0);
        game::DAT_01174060::set(0);
    }
}

}  // namespace mc2vr::reimpl
