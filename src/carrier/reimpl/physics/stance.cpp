// HumanPhysicsActor_UpdateStance — see stance.hpp.

#include "reimpl/physics/stance.hpp"

#include "game/character.hpp"
#include "reimpl/physics/human_commands.hpp"
#include "vr/crouch.hpp"

namespace mc2vr::reimpl {

namespace {

template <typename T>
T &at(uint8_t *base, uintptr_t off)
{
    return *reinterpret_cast<T *>(base + off);
}

constexpr float kStandUpStep = 0.01f;  // 0x00b97eec

// The height of stance slot i's capsule above the feet (its top vertex plus
// the radius), 0 when the slot isn't a plausible capsule.
float capsule_top(uint8_t *actor, uint32_t i)
{
    namespace c = game::hkp_capsule;
    uint8_t *shape = reinterpret_cast<uint8_t **>(actor + game::human_actor::kShapes)[i];
    if (shape == nullptr || at<uint32_t>(shape, c::kType) != c::kCapsuleType) return 0.0f;
    const float r = at<float>(shape, c::kRadius);
    const float ya = at<float>(shape, c::kVertexA + 4), yb = at<float>(shape, c::kVertexB + 4);
    const float top = (ya > yb ? ya : yb) + r;
    return r > 0.05f && r < 1.0f && top > 0.3f && top < 3.0f ? top : 0.0f;
}

}  // namespace

void HumanPhysicsActor_UpdateStance(uint8_t *actor, float /*unused*/)
{
    namespace a = game::human_actor;
    const bool vr_player = actor == player_actor();
    crouch::StanceUpdate report;

    // 1. The requested stance, on the ground.
    const uint32_t stock = at<uint32_t>(actor, a::kStanceRequest);
    uint8_t *state = at<uint8_t *>(actor, a::kGroundStateObj);
    report.stock = stock;
    report.on_ground = at<uint32_t>(actor, a::kHavokState) == 0;
    // VR: the player's request from the head (vr/crouch.hpp).
    crouch::Stance want;
    if (vr_player) {
        float tops[2];
        for (uint32_t i = 0; i < 2; i++) tops[i] = capsule_top(actor, i);
        want = crouch::stance(at<uint32_t>(actor, a::kHandle), stock, tops);
    } else {
        want.request = stock;
        want.shape = stock == 1 ? 1u : stock == 2 ? 2u : 0u;
    }
    report.request = want.request;
    report.shape = want.shape;
    if (report.on_ground && want.request != at<uint32_t>(state, 0x18)) {
        report.tried = true;
        if (game::HumanPhysics_TrySetStance(actor, want.shape, 1)) {
            report.switched = true;
            state = at<uint8_t *>(actor, a::kGroundStateObj);
            at<uint32_t>(state, 0x18) = want.request;
            game::hkpCharacterStateOnGround_SetSpeed(state, at<float>(state, 0x1c + want.request * 4));
        }
    }

    // 2. The one-shot switch.
    if (at<uint8_t>(actor, a::kStanceOnce) != 0) {
        report.once = true;
        report.once_index = at<uint32_t>(actor, a::kStanceOnceIndex);
        report.once_check = at<uint8_t>(actor, a::kStanceOnceCheck) != 0;
        game::HumanPhysics_TrySetStance(actor, report.once_index, at<uint8_t>(actor, a::kStanceOnceCheck));
        at<uint8_t>(actor, a::kStanceOnce) = 0;
    }

    // 3. The one-shot stand-up, back to the ground state.
    if (at<uint8_t>(actor, a::kForceStand) != 0) {
        report.force_stand = true;
        at<uint8_t>(actor, a::kForceStand) = 0;
        if (game::HumanPhysics_TrySetStance(actor, 0, 1)) {
            alignas(16) uint8_t input[0xd0];
            alignas(16) uint8_t output[0x10];
            game::HumanPhysics_BuildCharacterInput(actor, input, kStandUpStep, 0.0f);
            game::hkpCharacterContext_SetState(at<uint8_t *>(actor, a::kContext), 0, input, output);
        }
    }

    // 4. The bone capsule.
    const uint32_t bone_pose = at<uint32_t>(actor, a::kBonePose);
    if (bone_pose != 0) {
        report.bone_pose = bone_pose;
        if (bone_pose == 1) {
            game::HumanPhysics_EnterBoneCapsuleStance(actor);
        } else {
            game::HumanPhysics_ExitBoneCapsuleStance(actor);
        }
        at<uint32_t>(actor, a::kBonePose) = 0;
    }

    game::PhysicsActor_UpdatePhantomAabb(actor);

    if (vr_player) {
        report.stance = at<uint32_t>(actor, a::kStance);
        state = at<uint8_t *>(actor, a::kGroundStateObj);
        for (int i = 0; i < 3; i++) report.speeds[i] = at<float>(state, 0x1c + i * 4);
        crouch::on_stance_update(report);
    }
}

}  // namespace mc2vr::reimpl
