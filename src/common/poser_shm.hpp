// Shared-memory protocol between the carrier (i386) and the poser server
// (x86_64): docs/poser_server.md.
//
// One named file mapping holds this struct. Fixed-width POD only (no
// pointers, no bool, no size_t): the same header is compiled by both builds,
// and the static_asserts below pin the layout so it matches on i386 and
// x86_64. Changing the layout means bumping kVersion, which is part of every
// object name, so a stale peer of another version never opens the mapping.
//
// Directions:
//   carrier -> server: config, the 60 Hz tracking samples (a ring behind a
//     write counter; the writer never waits) and the samples event;
//   server -> carrier: state, stats and the latest body (a seqlock).
// Counters are uint32 and wrap; differences stay exact.
#pragma once

#include <cstddef>
#include <cstdint>

#include "common/poser_names.h"

namespace mc2vr::poser_shm {

inline constexpr uint32_t kMagic = 0x5350434du;  // "MCPS"
inline constexpr uint32_t kVersion = 4;

// Named objects: common/poser_names.h (shared with the launcher, which is C).
inline constexpr const wchar_t *kMappingName = MC2VR_POSER_MAPPING_NAME;
inline constexpr const wchar_t *kSamplesEventName = MC2VR_POSER_SAMPLES_EVENT_NAME;  // auto-reset
inline constexpr const wchar_t *kReadyEventName = MC2VR_POSER_READY_EVENT_NAME;      // manual-reset

// ---- tracking samples (the carrier's tracking::Sample, as POD) ---------------------------

// Pose flags: XrSpaceLocationFlags bits (tracking.hpp kValid/kTracked).
inline constexpr uint32_t kOrientValid = 0x1, kPosValid = 0x2, kOrientTracked = 0x4, kPosTracked = 0x8;
inline constexpr uint32_t kPoseValid = kOrientValid | kPosValid;

// Pose slots: head (VIEW space: the eyes' centroid), grip L/R, aim L/R.
enum PoseSlot : uint32_t { kHead, kGripLeft, kGripRight, kAimLeft, kAimRight, kPoseSlots };

// Sample flags.
inline constexpr uint32_t kSampleGap = 1;  // discontinuity before this sample: don't difference across it

// OpenXR STAGE space (+X right, +Y up, -Z forward, metres), quaternion xyzw.
struct Pose {
    float pos[3];
    float rot[4];
    uint32_t flags;
};
static_assert(sizeof(Pose) == 32);

struct alignas(8) Sample {
    int64_t time;    // XrTime of the 60 Hz grid point, ns
    int64_t grid;    // grid index (consecutive within a run)
    uint32_t flags;  // kSampleGap
    uint32_t reserved;
    Pose pose[kPoseSlots];
};
static_assert(sizeof(Sample) == 184 && alignof(Sample) == 8);
static_assert(offsetof(Sample, grid) == 8 && offsetof(Sample, flags) == 16 && offsetof(Sample, pose) == 24);

inline constexpr uint32_t kRingSize = 128;  // samples; the server needs one at a time, 80 of history

// ---- the body (server -> carrier) ------------------------------------------------------------

inline constexpr uint32_t kJoints = 22;  // SMPL-H body joints 0..21 (docs/egoposer.md "Outputs")
inline constexpr uint32_t kWindowFrames = 80;  // EgoPoser's window (Body::window_frames is 1..80)

// One joint, in the carrier's tracking space (STAGE, unscaled metres).
//   global_rot: the joint frame in STAGE; its axes are SMPL's canonical ones
//     (+x body left, +y up, +z forward at rest), i.e. R_stage = W^T R_amass.
//   local_rot: relative to the parent joint's frame (frame-independent;
//     joint 0's is its global rotation in the AMASS world).
//   pos: the joint position, scale undone.
struct Joint {
    float global_rot[4];  // xyzw
    float local_rot[4];   // xyzw
    float pos[3];
    uint32_t reserved;
};
static_assert(sizeof(Joint) == 48);

// Body flags: how the inputs of the newest window frame were resolved.
inline constexpr uint32_t kBodyHeadHeld = 1u << 0;       // head invalid: last valid pose held
inline constexpr uint32_t kBodyLeftHeld = 1u << 1;       // left grip invalid: relaxing from its last valid pose
inline constexpr uint32_t kBodyRightHeld = 1u << 2;      // right grip invalid: relaxing from its last valid pose
inline constexpr uint32_t kBodyLeftRest = 1u << 3;       // left hand fully relaxed (rest pose beside the hip)
inline constexpr uint32_t kBodyRightRest = 1u << 4;      // right hand fully relaxed (rest pose beside the hip)
inline constexpr uint32_t kBodyWindowPadded = 1u << 5;   // fewer than 80 frames since the last gap (padded)

struct alignas(8) Body {
    int64_t time;            // XrTime of the sample this pose belongs to (its newest window frame): the
                             // tracking sample's grid time, which is a pose predicted to that display time
    int64_t grid;            // that sample's grid index
    uint32_t seq;            // inference number (1, 2, ...)
    uint32_t flags;          // kBody*
    float scale;             // template / player scale used (positions here are unscaled)
    uint32_t window_frames;  // real frames in the window (1..kWindowFrames; the rest padded)
    // Per hand (left, right): how much the grip drives it, 1 = tracked, 0 =
    // relaxed. A grip that goes invalid (or inactive) relaxes over
    // kHandRelaxS, a returning one over kHandReturnS (VR practice: no hand
    // frozen in mid-air, no snapping). The carrier weights its hand IK by it.
    float hand_tracked[2];
    // The pelvis's global rotation (STAGE, xyzw) before the temporal filter
    // (docs/poser_server.md "Temporal filter"), for the filter's diagnostics;
    // joint[0].global_rot is the filtered one.
    float raw_pelvis_rot[4];
    Joint joint[kJoints];
};
static_assert(sizeof(Body) == 56 + 22 * 48 && alignof(Body) == 8);
inline constexpr double kHandRelaxS = 0.3;
inline constexpr double kHandReturnS = 0.2;

// The SMPL-H rest skeleton the server uses (betas 0, male), so a consumer can
// retarget relative to it. SMPL canonical frame (+x left, +y up, +z forward),
// metres, T-pose, template units.
struct RestSkeleton {
    int32_t parent[kJoints];      // -1 for the pelvis
    float joint[kJoints][3];      // rest joint positions (J_regressor . v_template)
    float eye_height;             // eyes' midpoint above the soles
    float head_height;            // joint 15 above the soles
    // The grip -> wrist mapping per hand (left, right), derived from the
    // template's hand (docs/egoposer.md "Grip -> wrist"): the wrist frame is
    // R_grip * grip_to_wrist (xyzw), the wrist joint at
    // p_grip + R_wrist * grip_offset (wrist frame, template metres).
    float grip_to_wrist[2][4];
    float grip_offset[2][3];
};
static_assert(sizeof(RestSkeleton) == 22 * 4 + 22 * 12 + 8 + 32 + 24);

// ---- server state -------------------------------------------------------------------------------

enum ServerState : uint32_t {
    kServerAbsent = 0,    // never started (or not yet)
    kServerStarting = 1,  // loading files
    kServerReady = 2,     // serving
    kServerFailed = 3,    // see ServerError; it stays up only to report, then exits
};
enum ServerError : uint32_t {
    kErrNone = 0,
    kErrCpu = 1,          // no AVX2/FMA
    kErrWeights = 2,      // egoposer.weights missing or invalid
    kErrRest = 3,         // rest_joints.bin missing or invalid
    kErrSelfTest = 4,     // the forward pass produced non-finite output
};

// ---- the mapping -----------------------------------------------------------------------------

struct alignas(64) Shm {
    // identity (both sides write the same constants when they open it)
    uint32_t magic;
    uint32_t version;
    uint32_t size;  // sizeof(Shm)
    uint32_t reserved0;

    // ---- carrier -> server
    uint32_t carrier_pid;
    float player_eye_height;  // the player's standing eye height, m (conf player_eye_height, required)
    uint32_t samples_written; // ring[i % kRingSize] holds sample i once this passes i
    uint32_t reserved1[13];
    Sample ring[kRingSize];

    // ---- server -> carrier (alignas: own cache lines)
    alignas(64) uint32_t server_pid;
    uint32_t server_state;     // ServerState
    uint32_t server_error;     // ServerError
    uint32_t heartbeat;        // incremented at least every 100 ms while alive
    uint32_t inferences;       // forward passes done
    uint32_t infer_us_total;   // their summed wall time, us (wraps)
    uint32_t infer_us_last;
    uint32_t samples_consumed; // samples the server read
    uint32_t samples_lapped;   // samples overwritten before it read them
    uint32_t threads;          // forward-pass threads
    uint32_t reserved2[6];
    RestSkeleton rest;         // valid once server_state == kServerReady
    alignas(64) uint32_t body_seq;  // seqlock: odd while the server writes body
    uint32_t reserved3;
    Body body;
};
static_assert(offsetof(Shm, carrier_pid) == 16 && offsetof(Shm, ring) == 80);
static_assert(offsetof(Shm, server_pid) == 80 + kRingSize * 184 + 48);  // 23680, 64-aligned
static_assert(offsetof(Shm, server_pid) % 64 == 0 && offsetof(Shm, body_seq) % 64 == 0);
static_assert(offsetof(Shm, body) % 8 == 0);
static_assert(offsetof(Shm, body) == 24200 && sizeof(Shm) == 25344);

// ---- atomics on shared fields (both builds are GCC/MinGW) ------------------------------------

inline uint32_t load_acquire(const uint32_t &v) { return __atomic_load_n(&v, __ATOMIC_ACQUIRE); }
inline uint32_t load_relaxed(const uint32_t &v) { return __atomic_load_n(&v, __ATOMIC_RELAXED); }
inline void store_release(uint32_t &v, uint32_t x) { __atomic_store_n(&v, x, __ATOMIC_RELEASE); }
inline void store_relaxed(uint32_t &v, uint32_t x) { __atomic_store_n(&v, x, __ATOMIC_RELAXED); }
inline void fence_acquire() { __atomic_thread_fence(__ATOMIC_ACQUIRE); }
inline void fence_release() { __atomic_thread_fence(__ATOMIC_RELEASE); }
inline float load_float(const float &v)
{
    float r;
    __atomic_load(&v, &r, __ATOMIC_RELAXED);
    return r;
}
inline void store_float(float &v, float x) { __atomic_store(&v, &x, __ATOMIC_RELAXED); }

} // namespace mc2vr::poser_shm
