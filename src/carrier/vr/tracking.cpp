// Head and controller tracking on a 60 Hz grid — see tracking.hpp.

#include "vr/tracking.hpp"

#include <windows.h>

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "log.hpp"
#include "vr/fpu_precision.hpp"
#include "vr/poser_link.hpp"

namespace mc2vr::tracking {

namespace {

// ---- the runtime's entry points ----------------------------------------------------------
#define MC2VR_TRACKING_FUNCS(X)                                                                         \
    X(xrResultToString) X(xrStringToPath) X(xrPathToString) X(xrCreateActionSet) X(xrDestroyActionSet) \
    X(xrCreateAction) X(xrSuggestInteractionProfileBindings) X(xrAttachSessionActionSets)              \
    X(xrCreateActionSpace) X(xrSyncActions) X(xrGetActionStatePose) X(xrGetActionStateFloat) X(xrGetActionStateVector2f) X(xrLocateSpace)                \
    X(xrGetCurrentInteractionProfile)         \
    X(xrEnumerateReferenceSpaces) X(xrCreateReferenceSpace) X(xrDestroySpace)

struct Xr {
#define X(name) PFN_##name name = nullptr;
    MC2VR_TRACKING_FUNCS(X)
#undef X
};
Xr xr;

// Longest gap between two located frames that is bridged by interpolation;
// a longer one (a load stall) restarts the sample run with kSampleGap.
constexpr int64_t kMaxBridgeNs = 250ll * 1000 * 1000;

// ---- session objects (render thread at setup/teardown; frame thread reads) ------------
XrInstance g_inst = XR_NULL_HANDLE;
XrSession g_session = XR_NULL_HANDLE;
XrActionSet g_set = XR_NULL_HANDLE;
XrAction g_grip = XR_NULL_HANDLE, g_aim = XR_NULL_HANDLE;
constexpr uint32_t kActions = static_cast<uint32_t>(Action::kCount);
XrAction g_action[kActions] = {};  // the semantic input actions (Action)
// The latest button values per hand (0 when inactive): frame thread writes, any thread reads.
std::atomic<float> g_action_value[kActions][2] = {};  // [action][hand], the latest value
constexpr uint32_t kCommands = static_cast<uint32_t>(Command::kCount);
XrAction g_command[kCommands] = {};  // the hand-agnostic game commands (Command)
std::atomic<float> g_command_value[kCommands][2] = {};  // [command][x, y], the latest value
XrPath g_hand_path[2] = {XR_NULL_PATH, XR_NULL_PATH};  // /user/hand/left, /user/hand/right
XrSpace g_space[kPoseCount] = {};                     // VIEW, grip L/R, aim L/R
XrSpace g_track = XR_NULL_HANDLE;                     // STAGE, or LOCAL moved down
XrReferenceSpaceType g_track_type = XR_REFERENCE_SPACE_TYPE_STAGE;
XrSpace g_local = XR_NULL_HANDLE;                     // LOCAL (identity), the render space
std::atomic<bool> g_ready{false};

// ---- the tracking space in LOCAL (frame thread writes, any thread reads) ------------------
SRWLOCK g_t2l_lock = SRWLOCK_INIT;
Pose g_t2l;          // flags = the location's valid bits
uint64_t g_t2l_ms = 0;
// The relation last logged (log_t2l), frame thread.
Pose g_t2l_logged;
bool g_t2l_logged_valid = false;

// Where the runtime put LOCAL against STAGE, at the first location and on
// every change past 1 cm / 0.5 deg (a recentre): the alignment check's
// context (docs/body_placement.md "Alignment check"). The body assumes the
// two are both gravity-aligned (tracking_in_local): the tilt should be 0.
void log_t2l(const Pose &t)
{
    if (g_t2l_logged_valid) {
        const float d = math::distance(t.pos, g_t2l_logged.pos);
        const float c = std::fabs(t.rot.x * g_t2l_logged.rot.x + t.rot.y * g_t2l_logged.rot.y +
                                  t.rot.z * g_t2l_logged.rot.z + t.rot.w * g_t2l_logged.rot.w);
        const float a = 2.0f * std::acos(c < 1.0f ? c : 1.0f) * 57.29578f;
        if (d < 0.01f && a < 0.5f) return;
    }
    const math::Quat q = math::normalized(t.rot);
    const math::Vec3 f = math::rotate(q, math::Vec3{0, 0, -1});
    const float up = math::rotate(q, math::Vec3{0, 1, 0}).y;
    MC2VR_LOG("tracking: STAGE in LOCAL %s: position (%.3f, %.3f, %.3f) m, yaw %.1f deg, tilt %.3f deg (q %.4f %.4f %.4f %.4f)",
              g_t2l_logged_valid ? "changed" : "located", (double)t.pos.x, (double)t.pos.y,
              (double)t.pos.z, (double)(std::atan2(-f.x, -f.z) * 57.29578f),
              (double)(std::acos(up < 1.0f ? (up > -1.0f ? up : -1.0f) : 1.0f) * 57.29578f), (double)q.x, (double)q.y,
              (double)q.z, (double)q.w);
    g_t2l_logged = t;
    g_t2l_logged_valid = true;
}

// ---- frame thread: resampling state -----------------------------------------------------
struct Raw {
    XrTime time = 0;
    Pose pose[kPoseCount];
};
Raw g_prev;
bool g_have_prev = false;
bool g_pending_gap = true;  // the next sample starts a run
int64_t g_next_n = 0;       // the next grid index to produce

// ---- the ring (frame thread writes, any thread reads) -------------------------------------
Sample g_ring[kRingSize];
std::atomic<uint32_t> g_written{0};  // samples published (wraps; differences stay exact)
std::atomic<uint64_t> g_produced{0};

// ---- the per-frame ring (frame thread writes, any thread reads) ----------------------------
// The same sequence-counter scheme as the sample ring.
Located g_located[kLocatedRing];
std::atomic<uint32_t> g_located_written{0};

void publish_located(const Located &l)
{
    const uint32_t n = g_located_written.load(std::memory_order_relaxed);
    std::atomic_thread_fence(std::memory_order_release);
    g_located[n % kLocatedRing] = l;
    g_located_written.store(n + 1, std::memory_order_release);
}

// The located frame at `time` among the published ones. 1 found, 0 not
// published yet (every published frame is older), -1 not in the ring.
int find_located(int64_t time, Located *out)
{
    for (int attempt = 0; attempt < 8; attempt++) {
        const uint32_t w1 = g_located_written.load(std::memory_order_acquire);
        // At most size - 1: the writer's next slot (w1 % size) may be half written.
        const uint32_t count = w1 < kLocatedRing - 1 ? w1 : kLocatedRing - 1;
        int result = count == 0 ? 0 : -1;
        for (uint32_t i = 0; i < count; i++) {  // newest first
            const Located &l = g_located[(w1 - 1 - i) % kLocatedRing];
            if (i == 0 && l.time < time) {
                result = 0;
                break;
            }
            if (l.time == time) {
                *out = l;
                result = 1;
                break;
            }
        }
        std::atomic_thread_fence(std::memory_order_acquire);
        const uint32_t w2 = g_located_written.load(std::memory_order_relaxed);
        if (w2 - (w1 - count) < kLocatedRing) return result;  // nothing copied or compared was overwritten
    }
    return -1;
}

// ---- 10 s window (frame thread writes, poller reads; under g_stat_lock) -----------------
SRWLOCK g_stat_lock = SRWLOCK_INIT;
struct Window {
    uint64_t frames = 0, samples = 0, gaps = 0, non_monotonic = 0;
    uint64_t sync_unfocused = 0, sync_fail = 0, locate_fail = 0;
    uint64_t hand_inactive[2] = {};  // frames a hand's pose actions were inactive (no input focus, no device)
    uint64_t valid[kPoseCount] = {}, tracked[kPoseCount] = {};
};
Window w;
ULONGLONG w_start = 0;
const char *g_space_name = "none";              // under g_stat_lock
char g_profile[2][XR_MAX_PATH_LENGTH] = {"none", "none"};  // under g_stat_lock
enum class State { NoSession, Ready, Off };
State g_state = State::NoSession;  // under g_stat_lock

const char *result_name(XrResult r)
{
    static thread_local char buf[XR_MAX_RESULT_STRING_SIZE];
    if (xr.xrResultToString == nullptr || XR_FAILED(xr.xrResultToString(g_inst, r, buf))) {
        snprintf(buf, sizeof(buf), "XrResult %d", (int)r);
    }
    return buf;
}

bool ok(XrResult r, const char *what)
{
    if (XR_SUCCEEDED(r)) return true;
    static std::atomic<uint32_t> logged{0};
    if (logged++ < 16) MC2VR_LOG("tracking: %s failed: %s", what, result_name(r));
    return false;
}

XrPath path(const char *s)
{
    XrPath p = XR_NULL_PATH;
    if (!ok(xr.xrStringToPath(g_inst, s, &p), s)) return XR_NULL_PATH;
    return p;
}

void set_state(State s, const char *space_name)
{
    AcquireSRWLockExclusive(&g_stat_lock);
    g_state = s;
    g_space_name = space_name;
    w = Window{};
    w_start = GetTickCount64();
    ReleaseSRWLockExclusive(&g_stat_lock);
}

// ---- actions --------------------------------------------------------------------------------

bool create_action(const char *name, const char *localized, XrAction *out,
                   XrActionType type = XR_ACTION_TYPE_POSE_INPUT, bool per_hand = true)
{
    XrActionCreateInfo ai{XR_TYPE_ACTION_CREATE_INFO};
    strcpy(ai.actionName, name);
    strcpy(ai.localizedActionName, localized);
    ai.actionType = type;
    ai.countSubactionPaths = per_hand ? 2 : 0;
    ai.subactionPaths = per_hand ? g_hand_path : nullptr;
    return ok(xr.xrCreateAction(g_set, &ai, out), name);
}

// The semantic actions (Action order): OpenXR name and the localized name
// the runtime's binding UI shows (docs/input_injection.md "Source: OpenXR actions").
struct ActionInfo {
    const char *name, *localized;
};
constexpr ActionInfo kActionInfo[kActions] = {
    {"grab", "Grab / hold"},
    {"fire", "Fire / use held item"},
    {"primary", "Use / next held item (context action; cycles a held body slot item)"},
};

// The game commands (Command order): hand-agnostic, so the runtime may bind
// them to either hand; move and turn are two-axis.
struct CommandInfo {
    const char *name, *localized;
    XrActionType type;
};
constexpr CommandInfo kCommandInfo[kCommands] = {
    {"move", "Move", XR_ACTION_TYPE_VECTOR2F_INPUT},
    {"turn", "Turn (snap)", XR_ACTION_TYPE_VECTOR2F_INPUT},
    {"sprint", "Sprint (click: run until you stop)", XR_ACTION_TYPE_FLOAT_INPUT},
    {"menu", "PDA (short) / Pause (long) / Menu back", XR_ACTION_TYPE_FLOAT_INPUT},
};

// Binding suggestions. Every profile binds the same pose inputs; each
// semantic action has a per-profile, per-hand input path (nullptr: the
// controller has no such input); each command a full input path on one
// hand.
struct Profile {
    const char *path;
    const char *input[kActions][2];   // under /user/hand/<side>, Action order, [left, right]
    const char *command[kCommands];   // full paths, Command order
};
// Grab: Index's squeeze is the hand closing on the controller (capacitive
// plus force), Touch's the grip trigger, Vive's the grip click. Fire: the
// trigger. Primary: the lower face button (Touch: left X, right A; Index: A;
// Vive: the menu button).
// Move: the left thumbstick (Vive: trackpad); turn: the right one; sprint:
// the left thumbstick click (Vive: the left trackpad click); menu: left B
// (Touch: left Y; Vive: right trackpad click).
const Profile kProfiles[] = {
    {"/interaction_profiles/valve/index_controller",
     {{"/input/squeeze/value", "/input/squeeze/value"},
      {"/input/trigger/value", "/input/trigger/value"},
      {"/input/a/click", "/input/a/click"}},
     {"/user/hand/left/input/thumbstick", "/user/hand/right/input/thumbstick", "/user/hand/left/input/thumbstick/click",
      "/user/hand/left/input/b/click"}},
    {"/interaction_profiles/oculus/touch_controller",
     {{"/input/squeeze/value", "/input/squeeze/value"},
      {"/input/trigger/value", "/input/trigger/value"},
      {"/input/x/click", "/input/a/click"}},
     {"/user/hand/left/input/thumbstick", "/user/hand/right/input/thumbstick", "/user/hand/left/input/thumbstick/click",
      "/user/hand/left/input/y/click"}},
    {"/interaction_profiles/htc/vive_controller",
     {{"/input/squeeze/click", "/input/squeeze/click"},
      {"/input/trigger/value", "/input/trigger/value"},
      {"/input/menu/click", "/input/menu/click"}},
     {"/user/hand/left/input/trackpad", "/user/hand/right/input/trackpad", "/user/hand/left/input/trackpad/click",
      "/user/hand/right/input/trackpad/click"}},
    // The spec's fallback, every runtime has it.
    {"/interaction_profiles/khr/simple_controller",
     {{nullptr, nullptr}, {"/input/select/click", "/input/select/click"}, {nullptr, nullptr}},
     {nullptr, nullptr, nullptr, nullptr}},
};

XrPath hand_input(int hand, const char *input)
{
    char p[XR_MAX_PATH_LENGTH];
    snprintf(p, sizeof(p), "/user/hand/%s%s", hand == 0 ? "left" : "right", input);
    return path(p);
}

void suggest_bindings()
{
    for (const Profile &profile : kProfiles) {
        XrActionSuggestedBinding b[4 + 2 * kActions + kCommands] = {
            {g_grip, hand_input(0, "/input/grip/pose")},  {g_grip, hand_input(1, "/input/grip/pose")},
            {g_aim, hand_input(0, "/input/aim/pose")},    {g_aim, hand_input(1, "/input/aim/pose")},
        };
        uint32_t n = 4;
        for (uint32_t a = 0; a < kActions; a++) {
            for (int h = 0; h < 2; h++) {
                if (profile.input[a][h] != nullptr) b[n++] = {g_action[a], hand_input(h, profile.input[a][h])};
            }
        }
        for (uint32_t c = 0; c < kCommands; c++) {
            if (profile.command[c] != nullptr) b[n++] = {g_command[c], path(profile.command[c])};
        }
        XrInteractionProfileSuggestedBinding sb{XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING};
        sb.interactionProfile = path(profile.path);
        sb.countSuggestedBindings = n;
        sb.suggestedBindings = b;
        const XrResult r = xr.xrSuggestInteractionProfileBindings(g_inst, &sb);
        MC2VR_LOG("tracking: bindings for %s: %s", profile.path, XR_SUCCEEDED(r) ? "ok" : result_name(r));
    }
}

// The tracking space: STAGE (floor origin), required (docs/full_body.md).
bool create_tracking_space(const char **name)
{
    bool has_stage = false;
    uint32_t n = 0;
    if (ok(xr.xrEnumerateReferenceSpaces(g_session, 0, &n, nullptr), "xrEnumerateReferenceSpaces") && n > 0) {
        XrReferenceSpaceType types[16];
        n = n > 16 ? 16 : n;
        if (XR_SUCCEEDED(xr.xrEnumerateReferenceSpaces(g_session, n, &n, types))) {
            for (uint32_t i = 0; i < n; i++) has_stage = has_stage || types[i] == XR_REFERENCE_SPACE_TYPE_STAGE;
        }
    }
    if (!has_stage) fatal("tracking: the runtime offers no STAGE space (set up room-scale in SteamVR)");
    XrReferenceSpaceCreateInfo rsi{XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
    rsi.poseInReferenceSpace.orientation.w = 1.0f;
    rsi.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_STAGE;
    if (!ok(xr.xrCreateReferenceSpace(g_session, &rsi, &g_track), "xrCreateReferenceSpace(STAGE)")) return false;
    g_track_type = XR_REFERENCE_SPACE_TYPE_STAGE;
    *name = "STAGE";
    return true;
}

void destroy_objects()
{
    for (XrSpace &s : g_space) {
        if (s != XR_NULL_HANDLE && xr.xrDestroySpace) xr.xrDestroySpace(s);
        s = XR_NULL_HANDLE;
    }
    if (g_track != XR_NULL_HANDLE && xr.xrDestroySpace) xr.xrDestroySpace(g_track);
    g_track = XR_NULL_HANDLE;
    if (g_local != XR_NULL_HANDLE && xr.xrDestroySpace) xr.xrDestroySpace(g_local);
    g_local = XR_NULL_HANDLE;
    AcquireSRWLockExclusive(&g_t2l_lock);
    g_t2l = Pose{};
    ReleaseSRWLockExclusive(&g_t2l_lock);
    if (g_set != XR_NULL_HANDLE && xr.xrDestroyActionSet) xr.xrDestroyActionSet(g_set);  // its actions too
    g_set = XR_NULL_HANDLE;
    g_grip = g_aim = XR_NULL_HANDLE;
    for (XrAction &a : g_action) a = XR_NULL_HANDLE;
    for (XrAction &a : g_command) a = XR_NULL_HANDLE;
}

// ---- resampling (frame thread) ----------------------------------------------------------------

Pose interpolate(const Pose &a, const Pose &b, float u)
{
    Pose r;
    const bool ao = (a.flags & kOrientValid) != 0, bo = (b.flags & kOrientValid) != 0;
    const bool ap = (a.flags & kPosValid) != 0, bp = (b.flags & kPosValid) != 0;
    r.rot = ao && bo ? math::slerp(a.rot, b.rot, u) : bo ? b.rot : a.rot;
    r.pos = ap && bp ? a.pos + (b.pos - a.pos) * u : bp ? b.pos : a.pos;
    r.flags = ((a.flags | b.flags) & kValid) | (a.flags & b.flags & kTracked);
    return r;
}

void publish(const Sample &s)
{
    // Sequence-counter ring: slot (written % size) is overwritten only after
    // `written` says so; readers check it again after copying (read_latest).
    const uint32_t n = g_written.load(std::memory_order_relaxed);
    std::atomic_thread_fence(std::memory_order_release);
    g_ring[n % kRingSize] = s;
    g_written.store(n + 1, std::memory_order_release);
    g_produced.fetch_add(1, std::memory_order_relaxed);
    poser_link::publish(s);  // the HMD-mode sample source of the poser server

    AcquireSRWLockExclusive(&g_stat_lock);
    w.samples++;
    w.gaps += (s.flags & kSampleGap) ? 1 : 0;
    for (uint32_t i = 0; i < kPoseCount; i++) {
        w.valid[i] += (s.pose[i].flags & kValid) == kValid ? 1 : 0;
        w.tracked[i] += (s.pose[i].flags & kTracked) == kTracked ? 1 : 0;
    }
    ReleaseSRWLockExclusive(&g_stat_lock);
}

// One located frame: emit every grid point in (previous frame, this frame].
void resample(const Raw &cur)
{
    if (!g_have_prev) {
        g_prev = cur;
        g_have_prev = true;
        g_next_n = cur.time * kGridDen / kGridNum + 1;  // the first grid point after this frame
        g_pending_gap = true;
        return;
    }
    if (cur.time <= g_prev.time) {
        AcquireSRWLockExclusive(&g_stat_lock);
        w.non_monotonic++;
        ReleaseSRWLockExclusive(&g_stat_lock);
        return;
    }
    if (cur.time - g_prev.time > kMaxBridgeNs) {
        // A stall: don't interpolate across it. Restart at the last grid point
        // up to this frame, holding this frame's poses.
        Sample s;
        s.grid = cur.time * kGridDen / kGridNum;
        s.time = grid_time(s.grid);
        s.flags = kSampleGap;
        for (uint32_t i = 0; i < kPoseCount; i++) s.pose[i] = cur.pose[i];
        publish(s);
        g_pending_gap = false;
        g_next_n = s.grid + 1;
        g_prev = cur;
        return;
    }
    const int64_t span = cur.time - g_prev.time;
    for (int64_t g = grid_time(g_next_n); g <= cur.time; g = grid_time(++g_next_n)) {
        if (g <= g_prev.time) continue;  // only after a reset of g_next_n
        Sample s;
        s.grid = g_next_n;
        s.time = g;
        s.flags = g_pending_gap ? kSampleGap : 0;
        g_pending_gap = false;
        const float u = (float)((double)(g - g_prev.time) / (double)span);
        for (uint32_t i = 0; i < kPoseCount; i++) s.pose[i] = interpolate(g_prev.pose[i], cur.pose[i], u);
        publish(s);
    }
    g_prev = cur;
}

} // namespace

// ---- read side ----------------------------------------------------------------------------------

uint32_t read_latest(Sample *out, uint32_t n)
{
    if (n > kMaxRead) n = kMaxRead;
    for (int attempt = 0; attempt < 8; attempt++) {
        const uint32_t w1 = g_written.load(std::memory_order_acquire);
        const uint32_t count = w1 < n ? w1 : n;
        const uint32_t first = w1 - count;
        for (uint32_t i = 0; i < count; i++) out[i] = g_ring[(first + i) % kRingSize];
        std::atomic_thread_fence(std::memory_order_acquire);
        const uint32_t w2 = g_written.load(std::memory_order_relaxed);
        // The writer works on slot w2 % size next; the copy is intact unless
        // it reached the oldest copied slot.
        if (w2 - first < kRingSize) return count;
    }
    return 0;  // lapped every time (the reader was descheduled for seconds)
}

bool located_at(int64_t display_time, Located *out)
{
    return find_located(display_time, out) == 1;
}

bool latest_located(Located *out)
{
    for (int attempt = 0; attempt < 8; attempt++) {
        const uint32_t w1 = g_located_written.load(std::memory_order_acquire);
        if (w1 == 0) return false;
        const Located l = g_located[(w1 - 1) % kLocatedRing];
        std::atomic_thread_fence(std::memory_order_acquire);
        const uint32_t w2 = g_located_written.load(std::memory_order_relaxed);
        if (w2 - (w1 - 1) < kLocatedRing) {
            *out = l;
            return true;
        }
    }
    return false;
}

bool tracking_in_local(Pose *out)
{
    AcquireSRWLockShared(&g_t2l_lock);
    const Pose t = g_t2l;
    const uint64_t ms = g_t2l_ms;
    ReleaseSRWLockShared(&g_t2l_lock);
    if ((t.flags & kValid) != kValid || ms == 0 || GetTickCount64() - ms > 1000) return false;
    *out = t;
    return true;
}

uint64_t produced()
{
    return g_produced.load(std::memory_order_relaxed);
}

// ---- session hooks --------------------------------------------------------------------------------

bool on_session_created(PFN_xrGetInstanceProcAddr gipa, XrInstance instance, XrSession session)
{
    g_inst = instance;
    g_session = session;
    bool resolved = true;
#define X(name)                                                                                     \
    if (XR_FAILED(gipa(instance, #name, reinterpret_cast<PFN_xrVoidFunction *>(&xr.name))) ||       \
        xr.name == nullptr) {                                                                       \
        MC2VR_LOG("tracking: runtime lacks %s", #name);                                             \
        resolved = false;                                                                           \
    }
    MC2VR_TRACKING_FUNCS(X)
#undef X
    const char *space_name = "none";
    bool good = resolved;
    if (good) {
        g_hand_path[0] = path("/user/hand/left");
        g_hand_path[1] = path("/user/hand/right");
        good = g_hand_path[0] != XR_NULL_PATH && g_hand_path[1] != XR_NULL_PATH;
    }
    if (good) {
        XrActionSetCreateInfo si{XR_TYPE_ACTION_SET_CREATE_INFO};
        strcpy(si.actionSetName, "gameplay");
        strcpy(si.localizedActionSetName, "Gameplay");
        good = ok(xr.xrCreateActionSet(g_inst, &si, &g_set), "xrCreateActionSet");
    }
    // Every action exists before the bindings are suggested and the set is
    // attached: an attached set can't change (button actions go here too).
    good = good && create_action("grip_pose", "Hand grip pose", &g_grip) &&
           create_action("aim_pose", "Hand aim pose", &g_aim);
    for (uint32_t a = 0; good && a < kActions; a++) {
        good = create_action(kActionInfo[a].name, kActionInfo[a].localized, &g_action[a], XR_ACTION_TYPE_FLOAT_INPUT);
    }
    for (uint32_t c = 0; good && c < kCommands; c++) {
        good = create_action(kCommandInfo[c].name, kCommandInfo[c].localized, &g_command[c], kCommandInfo[c].type,
                             false);
    }
    if (good) {
        suggest_bindings();
        XrSessionActionSetsAttachInfo at{XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO};
        at.countActionSets = 1;
        at.actionSets = &g_set;
        good = ok(xr.xrAttachSessionActionSets(g_session, &at), "xrAttachSessionActionSets");
    }
    if (good) {
        XrReferenceSpaceCreateInfo vi{XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
        vi.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_VIEW;  // origin = the eyes' centroid
        vi.poseInReferenceSpace.orientation.w = 1.0f;
        good = ok(xr.xrCreateReferenceSpace(g_session, &vi, &g_space[kHead]), "xrCreateReferenceSpace(VIEW)");
    }
    for (int hand = 0; good && hand < 2; hand++) {
        XrActionSpaceCreateInfo ai{XR_TYPE_ACTION_SPACE_CREATE_INFO};
        ai.subactionPath = g_hand_path[hand];
        ai.poseInActionSpace.orientation.w = 1.0f;
        ai.action = g_grip;
        good = ok(xr.xrCreateActionSpace(g_session, &ai, &g_space[kGripLeft + hand]), "xrCreateActionSpace(grip)");
        ai.action = g_aim;
        good = good &&
               ok(xr.xrCreateActionSpace(g_session, &ai, &g_space[kAimLeft + hand]), "xrCreateActionSpace(aim)");
    }
    good = good && create_tracking_space(&space_name);
    if (good) {
        // LOCAL as the renderer has it (identity pose), to relate the two
        // spaces each frame (stage_in_local).
        XrReferenceSpaceCreateInfo li{XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
        li.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL;
        li.poseInReferenceSpace.orientation.w = 1.0f;
        good = ok(xr.xrCreateReferenceSpace(g_session, &li, &g_local), "xrCreateReferenceSpace(LOCAL)");
    }
    if (!good) fatal("tracking: setting up the controller actions and spaces failed (see the tracking: lines)");
    g_have_prev = false;
    g_t2l_logged_valid = false;
    set_state(State::Ready, space_name);
    g_ready = true;
    MC2VR_LOG("tracking: action set attached (grip + aim poses, actions grab, fire; both hands); tracking space %s; 60 Hz grid",
              space_name);
    return true;
}

void on_frame_begun(XrTime display_time)
{
    if (!g_ready || display_time <= 0) return;
    const FullFpuPrecision fpu;  // the runtime's pose prediction does time math
    XrActiveActionSet active{g_set, XR_NULL_PATH};
    XrActionsSyncInfo si{XR_TYPE_ACTIONS_SYNC_INFO};
    si.countActiveActionSets = 1;
    si.activeActionSets = &active;
    const XrResult sr = xr.xrSyncActions(g_session, &si);

    // Which hand poses are live: the action state per hand (subaction path),
    // as OpenXR intends. Without input focus (XR_SESSION_NOT_FOCUSED: the
    // dashboard, standby, another app) every action is inactive, whatever the
    // space locations say; SteamVR keeps locating them as valid then (seen
    // 2026-12-20), so the location flags alone can't be trusted.
    bool live[kPoseCount];
    live[kHead] = true;
    uint64_t inactive[2] = {};
    for (uint32_t hand = 0; hand < 2; hand++) {
        const XrAction actions[2] = {g_grip, g_aim};
        const uint32_t poses[2] = {kGripLeft + hand, kAimLeft + hand};
        for (int a = 0; a < 2; a++) {
            XrActionStatePose st{XR_TYPE_ACTION_STATE_POSE};
            XrActionStateGetInfo gi{XR_TYPE_ACTION_STATE_GET_INFO};
            gi.action = actions[a];
            gi.subactionPath = g_hand_path[hand];
            live[poses[a]] = sr == XR_SUCCESS && XR_SUCCEEDED(xr.xrGetActionStatePose(g_session, &gi, &st)) &&
                             st.isActive == XR_TRUE;
        }
        inactive[hand] = live[kGripLeft + hand] ? 0 : 1;

        // The semantic actions: the latest value, 0 while inactive (no input focus).
        for (uint32_t a = 0; a < kActions; a++) {
            XrActionStateFloat fs{XR_TYPE_ACTION_STATE_FLOAT};
            XrActionStateGetInfo gi{XR_TYPE_ACTION_STATE_GET_INFO};
            gi.action = g_action[a];
            gi.subactionPath = g_hand_path[hand];
            const bool active = sr == XR_SUCCESS && XR_SUCCEEDED(xr.xrGetActionStateFloat(g_session, &gi, &fs)) &&
                                fs.isActive == XR_TRUE;
            g_action_value[a][hand].store(active ? fs.currentState : 0.0f, std::memory_order_relaxed);
        }
    }

    // The game commands: the latest value, 0 while inactive.
    for (uint32_t c = 0; c < kCommands; c++) {
        XrActionStateGetInfo gi{XR_TYPE_ACTION_STATE_GET_INFO};
        gi.action = g_command[c];
        float x = 0.0f, y = 0.0f;
        if (kCommandInfo[c].type == XR_ACTION_TYPE_VECTOR2F_INPUT) {
            XrActionStateVector2f vs{XR_TYPE_ACTION_STATE_VECTOR2F};
            if (sr == XR_SUCCESS && XR_SUCCEEDED(xr.xrGetActionStateVector2f(g_session, &gi, &vs)) &&
                vs.isActive == XR_TRUE) {
                x = vs.currentState.x;
                y = vs.currentState.y;
            }
        } else {
            XrActionStateFloat fs{XR_TYPE_ACTION_STATE_FLOAT};
            if (sr == XR_SUCCESS && XR_SUCCEEDED(xr.xrGetActionStateFloat(g_session, &gi, &fs)) &&
                fs.isActive == XR_TRUE) {
                x = fs.currentState;
            }
        }
        g_command_value[c][0].store(x, std::memory_order_relaxed);
        g_command_value[c][1].store(y, std::memory_order_relaxed);
    }

    Raw cur;
    cur.time = display_time;
    uint64_t locate_fail = 0;
    for (uint32_t i = 0; i < kPoseCount; i++) {
        if (!live[i]) continue;  // flags 0
        XrSpaceLocation loc{XR_TYPE_SPACE_LOCATION};
        if (!ok(xr.xrLocateSpace(g_space[i], g_track, display_time, &loc), "xrLocateSpace")) {
            locate_fail++;
            continue;  // flags 0
        }
        Pose &p = cur.pose[i];
        p.flags = (uint32_t)loc.locationFlags & (kValid | kTracked);
        p.pos = {loc.pose.position.x, loc.pose.position.y, loc.pose.position.z};
        p.rot = {loc.pose.orientation.x, loc.pose.orientation.y, loc.pose.orientation.z, loc.pose.orientation.w};
    }
    // The tracking space in LOCAL (they move apart on a recentre).
    {
        XrSpaceLocation loc{XR_TYPE_SPACE_LOCATION};
        if (ok(xr.xrLocateSpace(g_track, g_local, display_time, &loc), "xrLocateSpace(tracking in LOCAL)") &&
            (loc.locationFlags & kValid) == kValid) {
            Pose t;
            t.flags = (uint32_t)loc.locationFlags & (kValid | kTracked);
            t.pos = {loc.pose.position.x, loc.pose.position.y, loc.pose.position.z};
            t.rot = {loc.pose.orientation.x, loc.pose.orientation.y, loc.pose.orientation.z, loc.pose.orientation.w};
            AcquireSRWLockExclusive(&g_t2l_lock);
            g_t2l = t;
            g_t2l_ms = GetTickCount64();
            ReleaseSRWLockExclusive(&g_t2l_lock);
            log_t2l(t);
        }
    }

    AcquireSRWLockExclusive(&g_stat_lock);
    w.frames++;
    w.sync_unfocused += sr == XR_SESSION_NOT_FOCUSED ? 1 : 0;
    w.sync_fail += XR_FAILED(sr) ? 1 : 0;
    w.locate_fail += locate_fail;
    w.hand_inactive[0] += inactive[0];
    w.hand_inactive[1] += inactive[1];
    ReleaseSRWLockExclusive(&g_stat_lock);
    if (XR_FAILED(sr)) ok(sr, "xrSyncActions");
    Located located;
    located.time = cur.time;
    for (uint32_t i = 0; i < kPoseCount; i++) located.pose[i] = cur.pose[i];
    publish_located(located);
    resample(cur);
    poser_link::flush();  // wake the server once for this frame's samples
}

float action(Action a, int hand)
{
    const uint32_t i = static_cast<uint32_t>(a);
    return i < kActions && (hand == 0 || hand == 1) ? g_action_value[i][hand].load(std::memory_order_relaxed) : 0.0f;
}

Vec2 command(Command c)
{
    const uint32_t i = static_cast<uint32_t>(c);
    if (i >= kCommands) return {};
    return {g_command_value[i][0].load(std::memory_order_relaxed), g_command_value[i][1].load(std::memory_order_relaxed)};
}

void on_interaction_profile_changed()
{
    if (!g_ready) return;
    char name[2][XR_MAX_PATH_LENGTH];
    for (int hand = 0; hand < 2; hand++) {
        strcpy(name[hand], "none");
        XrInteractionProfileState st{XR_TYPE_INTERACTION_PROFILE_STATE};
        uint32_t len = 0;
        if (ok(xr.xrGetCurrentInteractionProfile(g_session, g_hand_path[hand], &st),
               "xrGetCurrentInteractionProfile") &&
            st.interactionProfile != XR_NULL_PATH &&
            XR_FAILED(xr.xrPathToString(g_inst, st.interactionProfile, sizeof(name[hand]), &len, name[hand]))) {
            strcpy(name[hand], "?");
        }
    }
    AcquireSRWLockExclusive(&g_stat_lock);
    const bool changed = memcmp(g_profile, name, sizeof(g_profile)) != 0;
    memcpy(g_profile, name, sizeof(g_profile));
    ReleaseSRWLockExclusive(&g_stat_lock);
    // The event can arrive several times per change; log changes only.
    if (changed) MC2VR_LOG("tracking: interaction profile left=%s right=%s", name[0], name[1]);
}

void on_reference_space_change(XrReferenceSpaceType type)
{
    if (!g_ready || type != g_track_type) return;
    g_pending_gap = true;  // the poses jump: the next sample starts a new run
    MC2VR_LOG("tracking: the tracking space changes (type %d) — next sample marked as a gap", (int)type);
}

void on_session_end()
{
    g_ready = false;
    destroy_objects();
    if (g_session != XR_NULL_HANDLE) set_state(State::Off, "none");
    g_session = XR_NULL_HANDLE;
    g_inst = XR_NULL_HANDLE;
}

void report_window()
{
    AcquireSRWLockExclusive(&g_stat_lock);
    const State state = g_state;
    const Window win = w;
    const char *space = g_space_name;
    char profile[2][XR_MAX_PATH_LENGTH];
    memcpy(profile, g_profile, sizeof(profile));
    const ULONGLONG now = GetTickCount64();
    const double secs = w_start != 0 && now > w_start ? (double)(now - w_start) / 1000.0 : 0.0;
    w = Window{};
    w_start = now;
    ReleaseSRWLockExclusive(&g_stat_lock);
    if (state == State::NoSession) return;
    if (state == State::Off) {
        MC2VR_LOG("tracking: off");
        return;
    }
    MC2VR_LOG("tracking: space=%s profile L=%s R=%s | frames=%llu samples=%llu (%.1f/s) gaps=%llu "
              "nonMonotonic=%llu | sync unfocused=%llu fail=%llu | hand inactive frames L=%llu R=%llu | locateFail=%llu",
              space, profile[0], profile[1], (unsigned long long)win.frames, (unsigned long long)win.samples,
              secs > 0.0 ? (double)win.samples / secs : 0.0, (unsigned long long)win.gaps,
              (unsigned long long)win.non_monotonic, (unsigned long long)win.sync_unfocused,
              (unsigned long long)win.sync_fail, (unsigned long long)win.hand_inactive[0],
              (unsigned long long)win.hand_inactive[1], (unsigned long long)win.locate_fail);

    // The hand-off as a consumer sees it: the latest EgoPoser window.
    static Sample last[80];  // poller thread only
    const uint32_t n = read_latest(last, 80);
    uint32_t breaks = 0;
    for (uint32_t i = 1; i < n; i++) {
        breaks += (last[i].grid != last[i - 1].grid + 1 || (last[i].flags & kSampleGap)) ? 1 : 0;
    }
    MC2VR_LOG("tracking: valid/tracked samples head=%llu/%llu gripL=%llu/%llu gripR=%llu/%llu aimL=%llu/%llu "
              "aimR=%llu/%llu | ring: read %u of 80, breaks=%u, produced=%llu",
              (unsigned long long)win.valid[kHead], (unsigned long long)win.tracked[kHead],
              (unsigned long long)win.valid[kGripLeft], (unsigned long long)win.tracked[kGripLeft],
              (unsigned long long)win.valid[kGripRight], (unsigned long long)win.tracked[kGripRight],
              (unsigned long long)win.valid[kAimLeft], (unsigned long long)win.tracked[kAimLeft],
              (unsigned long long)win.valid[kAimRight], (unsigned long long)win.tracked[kAimRight], n,
              breaks, (unsigned long long)produced());
    if (n == 0) return;
    const Sample &s = last[n - 1];
    auto flag_str = [](uint32_t f) { return (f & kTracked) == kTracked ? "T" : (f & kValid) == kValid ? "v" : "-"; };
    MC2VR_LOG("tracking: last grid=%lld head (%.2f, %.2f, %.2f)%s gripL (%.2f, %.2f, %.2f)%s "
              "gripR (%.2f, %.2f, %.2f)%s [T tracked, v valid/inferred, - invalid]",
              (long long)s.grid, s.pose[kHead].pos.x, s.pose[kHead].pos.y, s.pose[kHead].pos.z,
              flag_str(s.pose[kHead].flags), s.pose[kGripLeft].pos.x, s.pose[kGripLeft].pos.y,
              s.pose[kGripLeft].pos.z, flag_str(s.pose[kGripLeft].flags), s.pose[kGripRight].pos.x,
              s.pose[kGripRight].pos.y, s.pose[kGripRight].pos.z, flag_str(s.pose[kGripRight].flags));
}

} // namespace mc2vr::tracking
