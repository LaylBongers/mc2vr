// Timing of the tracked body's inputs (docs/full_body.md "Temporal handling"):
// every game frame is posed for its own display time, while EgoPoser's bodies
// arrive on the 60 Hz sample grid. Plain math (no game, OpenXR or Windows
// dependency), so tools/test/test_body_timing.cpp runs it offline.
//
//   - BodyHistory: the last few served bodies of one run, evaluated at a
//     frame's display time. Between two bodies the joints' global rotations
//     are slerped and their positions lerped; past the newest body the last
//     two bodies' velocities carry it on for at most one 60 Hz interval
//     (kMaxExtrapolationS), with the velocity ramped down to zero over that
//     interval, then it holds. A body that doesn't continue the run (a gap in
//     the samples, a restarted window) clears the history first, so nothing is
//     interpolated across a discontinuity.
//   - HandLatch: the grips relative to the head, from the controller poses
//     located for the frame's display time (tracking::located_at), the same
//     time as the camera's head pose. A frame whose grip isn't valid keeps the
//     last valid one; the server's per-hand weight fades its pin
//     (poser_shm::Body::hand_tracked).
#pragma once

#include <cstdint>

#include "common/poser_shm.hpp"
#include "vr/body_retarget.hpp"
#include "vr/vec_math.hpp"

namespace mc2vr::body_timing {

using math::Quat;
using math::Vec3;

inline constexpr int kJoints = poser_shm::kJoints;
inline constexpr int64_t kGridNs = 50000000 / 3;           // one 60 Hz sample interval, ns (16.67 ms)
inline constexpr int64_t kMaxExtrapolationNs = kGridNs;    // the furthest a body is carried past the newest

// The part of a served body the solve uses (poser_shm::Body).
struct BodySample {
    int64_t time = 0;            // XrTime of its sample (a pose predicted to that display time), ns
    int64_t grid = 0;            // its grid index
    uint32_t seq = 0;            // inference number
    uint32_t window_frames = 0;  // real frames in its window (1..poser_shm::kWindowFrames)
    Quat rot[kJoints];           // global rotations, STAGE (canonical joint axes)
    Vec3 pos[kJoints];           // positions, STAGE, player metric
};

BodySample from_shm(const poser_shm::Body &b);

// A body that follows `prev` in the same run: a later sample whose window grew
// by exactly the grid step (or stayed full). Anything else (a gap restarts
// the window at 1 frame; a server restart) is a discontinuity.
bool continues(const BodySample &prev, const BodySample &next);

// The body at a frame's display time.
struct Resampled {
    Quat rot[kJoints];
    Vec3 pos[kJoints];
    int64_t offset_ns = 0;         // the target time minus the newest body's (> 0: past it)
    int64_t extrapolated_ns = 0;   // how far it was carried past the newest body (0..kMaxExtrapolationNs)
};

class BodyHistory {
public:
    static constexpr int kKeep = 8;  // bodies kept (133 ms): the target time is within a few of the newest

    void reset() { n_ = 0; }
    bool empty() const { return n_ == 0; }
    const BodySample &newest() const { return b_[n_ - 1]; }
    // A served body. The newest one again (same seq) changes nothing; one that
    // doesn't continue the run starts a new history. Returns true when it was
    // added and started a new history (the first body, or a gap).
    bool push(const BodySample &b);
    // The body at `time` (requires !empty()). Before the oldest kept body: the
    // oldest. A single body: that body (no velocity to carry it on).
    void evaluate(int64_t time, Resampled &out) const;

private:
    BodySample b_[kKeep];  // oldest first
    int n_ = 0;
};

// The delay the body is played back at behind a frame's display time: a jitter
// buffer. EgoPoser's bodies arrive behind the frames (a grid sample exists only
// once a later frame was located, plus the inference): live about 11-28 ms
// past the newest body. Evaluating at the display time itself extrapolated
// nearly every frame, and extrapolating a standing body's noisy velocity made
// it jitter (2026-12-20). Played back this far behind, frames interpolate
// between two real bodies. Only the inner body lags by it: the head, hands and
// planted feet are pinned to the frame's own tracking.
//
// The delay follows the arrival lag: its target is the largest lag over the
// last kWindowFrames frames plus kMarginNs. It rises to the target at once (so
// frames stay inside the bodies) and falls toward it at kFallRate (a fraction
// of real time, so the body's playback speed changes by at most that much).
class PlaybackDelay {
public:
    static constexpr int kWindowFrames = 90;          // about 1 s at 90 Hz
    static constexpr int64_t kMarginNs = 2000000;     // 2 ms
    static constexpr double kFallRate = 0.05;         // the delay shrinks at 5% of real time at most
    void reset() { n_ = 0; delay_ = 0; last_time_ = 0; }
    // One frame: `lag` = its display time minus the newest body's time.
    // Returns the delay to evaluate the body at (display time - delay).
    int64_t update(int64_t display_time, int64_t lag);
    int64_t delay() const { return delay_; }
private:
    int64_t lags_[kWindowFrames] = {};
    int n_ = 0, head_ = 0;
    int64_t delay_ = 0, last_time_ = 0;
};

// One frame's located controller poses (tracking::located_at), all at the
// frame's display time: the head (VIEW) and the grips, STAGE. Tracked::valid
// = both valid bits.
struct FramePoses {
    int64_t time = 0;
    body_retarget::Tracked head;
    body_retarget::Tracked grip[2];
};

class HandLatch {
public:
    void reset() { *this = HandLatch{}; }
    // A grip valid in a frame whose head is valid is latched; the head
    // position the grips are taken relative to is the newest valid head.
    void update(const FramePoses &f);
    // Into the solve's inputs: Inputs::grip (the latched grips, each weighted
    // by weight[side], the server's hand_tracked) and Inputs::hand_origin.
    void apply(body_retarget::Inputs &in, const float weight[2]) const;
    // The time of the poses the latched grips came from (0: none yet).
    int64_t grip_time(int side) const { return time_[side]; }

private:
    Vec3 head_pos_;
    body_retarget::Tracked grip_[2];
    int64_t time_[2] = {};
};

} // namespace mc2vr::body_timing
