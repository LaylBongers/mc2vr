// AiTrack_SetPose — see track_pose.hpp.

#include "reimpl/ai/track_pose.hpp"

#include "game/ai.hpp"
#include "game/weapons.hpp"
#include "vr/crouch.hpp"

namespace mc2vr::reimpl {

namespace {

template <typename T>
T &at(uint8_t *base, uintptr_t off)
{
    return *reinterpret_cast<T *>(base + off);
}

// The aim-height row of a human's action state.
int aim_row(uint32_t state)
{
    namespace s = game::ai_state;
    if (state == s::kCrouchA || state == s::kCrouchB) return 1;
    if (state == s::kSwim || state == s::kLow) return 2;
    return 0;
}

}  // namespace

void AiTrack_SetPose(uint8_t *track, const game::Pose *sample)
{
    namespace t = game::ai_track;
    game::Pose &pose = at<game::Pose>(track, t::kPose);
    const uint32_t old_serial = pose.serial;
    pose.pos[0] = sample->pos[0];
    pose.pos[1] = sample->pos[1];
    pose.pos[2] = sample->pos[2];
    for (int i = 0; i < 4; i++) pose.quat[i] = sample->quat[i];
    pose.serial = (old_serial > sample->serial ? old_serial : sample->serial) + 1;

    // A human target: its aim point above the feet.
    const uint32_t flags = at<uint32_t>(track, t::kFlags);
    if ((flags & 1) == 0 && (flags & 0x1e) == 2) {
        const uint32_t handle = at<uint32_t>(track, t::kHandle);
        uint8_t *const *record =
            game::Relation_GetRecordOrDefault(reinterpret_cast<const void *>(game::g_Rel_00df8990), handle);
        if (*record != nullptr) {
            const uint32_t state = *reinterpret_cast<const uint32_t *>(*record + 4);
            float height = game::g_AiTrackAimHeight::at(aim_row(state));
            crouch::aim_height(handle, &height);  // VR: the player's head
            pose.serial++;
            pose.pos[1] = height + pose.pos[1];
        }
    }

    // The latched offset, in the target's frame.
    if (at<uint8_t>(track, t::kHasOffset) != 0) {
        float out[3];
        game::Pose_RotateVector(&pose, &at<float>(track, t::kOffset), out);
        pose.pos[0] += out[0];
        pose.pos[1] += out[1];
        pose.pos[2] += out[2];
    }
}

}  // namespace mc2vr::reimpl
