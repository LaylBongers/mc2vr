// The feature builder: the carrier's 60 Hz STAGE-space samples -> EgoPoser's
// 80 x 60 input window (docs/egoposer.md "Per-frame raw features",
// "In-network preprocessing"; docs/poser_server.md "Feature builder").
// Mirrored by tools/egoposer_features.py; tools/test/test_poser.cpp compares
// the two. Every constant here has a twin there.
//
// Ingestion (push), per sample:
//   - a gap starts a run: the sample's kSampleGap, the first sample, or a grid
//     index that isn't the previous one + 1 (samples lost);
//   - head and grips: a pose with both valid bits is used and remembered; an
//     invalid one holds the last valid pose (flag *Held); a grip never valid
//     yet sits at a rest pose under the head (flag *Rest).
// Window (build), for the newest sample:
//   - the last 80 frames; frames before the newest run's start are replaced
//     by copies of its first frame, with zero velocity (identity rotation
//     increment), as is that first frame;
//   - conversion to the AMASS world: p_A = s W p_X, R_A_head = W R_view
//     diag(-1,1,-1), R_A_wrist = W R_grip C, then the head-joint and wrist
//     offsets; s scales the player to the template's eye height;
//   - the 54 raw features, then the spatial and temporal preprocessing (60).
#pragma once

#include <cstdint>

#include "common/poser_shm.hpp"
#include "poser/files.hpp"
#include "poser/mat3.hpp"

namespace mc2vr::poser {

inline constexpr int kWindow = 80;

// ---- constants (tools/egoposer_features.py has the same) ----------------------------------
// Grip axes -> SMPL wrist axes, first guess (OPEN: calibrate; docs/egoposer.md).
inline const M3 kGripToWrist[2] = {M3::rows(0, -1, 0, -1, 0, 0, 0, 0, -1), M3::rows(0, 1, 0, 1, 0, 0, 0, 0, -1)};
// Wrist joint from the grip centre, wrist frame, template metres (OPEN: calibrate).
inline constexpr V3 kGripToWristOffset[2] = {{-0.08, 0, 0}, {0.08, 0, 0}};
// A grip never valid yet: offset from the head in its yaw frame (STAGE metres).
// A relaxed hand (grip lost or never tracked): this offset from the head, in
// the head's yaw frame (STAGE), with the head's yaw rotation.
inline constexpr V3 kRestHand[2] = {{-0.2, -0.6, -0.1}, {0.2, -0.6, -0.1}};
// A head never valid yet: identity at this height.
inline constexpr double kRestHeadHeight = 1.6;

// STAGE -> AMASS world, and the view axes -> SMPL head axes.
inline const M3 kStageToAmass = M3::rows(1, 0, 0, 0, 0, -1, 0, 1, 0);
inline const M3 kViewToHead = M3::rows(-1, 0, 0, 0, 1, 0, 0, 0, -1);

// Template / player scale (player_eye_height <= 0: none).
double scale_for(const Rest &rest, double player_eye_height);

struct Window {
    float feat[kWindow * 60];  // the net input
    V3 head_joint;             // joint 15 of the newest frame, AMASS world, scaled
    double scale = 1;
    uint32_t flags = 0;   // poser_shm::kBody*
    uint32_t frames = 0;  // real frames (the rest padded)
    int64_t time = 0, grid = 0;
    double hand_tracked[2] = {1, 1};  // the newest frame's (poser_shm::Body::hand_tracked)
};

class Builder {
public:
    void reset()
    {
        count_ = 0, have_prev_ = false, have_last_[0] = have_last_[1] = have_last_[2] = false;
        relax_[0] = relax_[1] = 1;
    }
    void push(const poser_shm::Sample &s);
    bool empty() const { return count_ == 0; }
    // The window for the newest pushed sample (requires !empty()).
    void build(const Rest &rest, double player_eye_height, Window &out) const;

private:
    struct Frame {
        bool gap;
        V3 pos[3];  // STAGE: head (eyes), grip L, grip R
        M3 rot[3];
        uint32_t flags;
        int64_t time, grid;
        double hand_tracked[2];
    };
    static constexpr int kHistory = kWindow + 1;  // + frame 0's predecessor
    Frame hist_[kHistory];
    int head_ = 0;    // next slot
    int count_ = 0;   // valid frames, <= kHistory
    bool have_prev_ = false;
    int64_t prev_grid_ = 0;
    double relax_[2] = {1, 1};  // per hand: 0 = tracked, 1 = relaxed (never tracked yet: relaxed)
    bool have_last_[3] = {};
    V3 last_pos_[3];
    M3 last_rot_[3];

    // i-th oldest frame of the history (0 <= i < count_)
    const Frame &at(int i) const { return hist_[(head_ - count_ + i + 2 * kHistory) % kHistory]; }
};

} // namespace mc2vr::poser
