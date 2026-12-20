// The poser server link — see poser_link.hpp.

#include "vr/poser_link.hpp"

#include <windows.h>

#include <atomic>
#include <cstdlib>
#include <cstring>

#include "log.hpp"

namespace mc2vr::poser_link {

namespace shm = poser_shm;

namespace {

static_assert((uint32_t)tracking::kPoseCount == (uint32_t)shm::kPoseSlots &&
              (uint32_t)tracking::kHead == (uint32_t)shm::kHead &&
              (uint32_t)tracking::kGripLeft == (uint32_t)shm::kGripLeft &&
              (uint32_t)tracking::kGripRight == (uint32_t)shm::kGripRight);
static_assert(tracking::kSampleGap == shm::kSampleGap && tracking::kOrientValid == shm::kOrientValid &&
              tracking::kPosValid == shm::kPosValid && tracking::kOrientTracked == shm::kOrientTracked &&
              tracking::kPosTracked == shm::kPosTracked);

float g_eye_height = 0.0f;  // conf poser_eye_height; required

shm::Shm *g_shm = nullptr;
HANDLE g_event = nullptr;

// producer side
uint32_t g_written = 0;  // our copy of samples_written (we're its only writer)
bool g_pending = false;
std::atomic<uint32_t> g_published{0};
std::atomic<int64_t> g_last_grid{0};

// poller side (report_window only)
uint32_t r_published = 0, r_inferences = 0, r_us_total = 0, r_heartbeat = 0, r_lapped = 0;
ULONGLONG r_start = 0;

const char *state_name(uint32_t s)
{
    switch (s) {
    case shm::kServerAbsent: return "absent";
    case shm::kServerStarting: return "starting";
    case shm::kServerReady: return "ready";
    case shm::kServerFailed: return "failed";
    default: return "?";
    }
}

const char *error_name(uint32_t e)
{
    switch (e) {
    case shm::kErrNone: return "none";
    case shm::kErrCpu: return "CPU lacks AVX2/FMA";
    case shm::kErrWeights: return "egoposer.weights missing or invalid";
    case shm::kErrRest: return "rest_joints.bin missing or invalid";
    case shm::kErrSelfTest: return "self-test failed";
    default: return "?";
    }
}

} // namespace

float eye_height() { return g_eye_height; }

bool set_eye_height(const char *value)
{
    char *end = nullptr;
    const double v = strtod(value, &end);
    if (end == value || *end != 0 || !(v >= 1.0 && v <= 2.3)) return false;
    g_eye_height = (float)v;
    return true;
}

void init()
{
    if (g_eye_height == 0.0f) {
        fatal("poser: poser_eye_height is not set in mc2vr.conf (your standing eye height in metres, 1.0..2.3)");
    }
    HANDLE mapping = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(shm::Shm),
                                        shm::kMappingName);
    const bool existed = GetLastError() == ERROR_ALREADY_EXISTS;
    auto *m = mapping ? static_cast<shm::Shm *>(MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(shm::Shm)))
                      : nullptr;
    HANDLE ev = CreateEventW(nullptr, FALSE, FALSE, shm::kSamplesEventName);
    if (!m || !ev) fatal("poser: shared memory / event creation failed (%lu)", GetLastError());
    // The launcher resumes the game only once the server is ready.
    if (!existed || shm::load_acquire(m->server_state) != shm::kServerReady) {
        fatal("poser: the poser server isn't running and ready (see mc2vr_launcher.log, mc2vr_poser.log)");
    }
    if (m->size != sizeof(shm::Shm)) {
        fatal("poser: the shared mapping has size %u, expected %u (server from another build)", m->size,
              (unsigned)sizeof(shm::Shm));
    }
    // The mapping and event handles stay open for the process lifetime.
    m->magic = shm::kMagic, m->version = shm::kVersion, m->size = sizeof(shm::Shm);
    m->carrier_pid = GetCurrentProcessId();
    shm::store_float(m->player_eye_height, g_eye_height);
    g_written = shm::load_relaxed(m->samples_written);
    g_event = ev;
    g_shm = m;
    MC2VR_LOG("poser: shared memory opened (protocol v%u, %u bytes); server ready (pid %u); player eye height %.2f m",
              shm::kVersion, (unsigned)sizeof(shm::Shm), m->server_pid, g_eye_height);
}

void publish(const tracking::Sample &s)
{
    if (!g_shm) return;
    shm::Sample &d = g_shm->ring[g_written % shm::kRingSize];
    shm::fence_release();
    d.time = s.time;
    d.grid = s.grid;
    d.flags = s.flags;
    d.reserved = 0;
    for (uint32_t i = 0; i < shm::kPoseSlots; i++) {
        const tracking::Pose &p = s.pose[i];
        d.pose[i] = {{p.pos.x, p.pos.y, p.pos.z}, {p.rot.x, p.rot.y, p.rot.z, p.rot.w}, p.flags};
    }
    shm::store_release(g_shm->samples_written, ++g_written);
    g_pending = true;
    g_published.fetch_add(1, std::memory_order_relaxed);
    g_last_grid.store(s.grid, std::memory_order_relaxed);
}

void flush()
{
    if (!g_pending) return;
    g_pending = false;
    SetEvent(g_event);
}

bool latest(Body &out)
{
    shm::Shm *m = g_shm;
    if (!m || shm::load_acquire(m->server_state) != shm::kServerReady) return false;
    for (int attempt = 0; attempt < 16; attempt++) {
        const uint32_t s1 = shm::load_acquire(m->body_seq);
        if (s1 & 1) continue;  // the server is writing it
        memcpy(&out, &m->body, sizeof out);
        shm::fence_acquire();
        if (shm::load_relaxed(m->body_seq) == s1) return s1 != 0;
    }
    return false;
}

bool rest(RestSkeleton &out)
{
    shm::Shm *m = g_shm;
    if (!m || shm::load_acquire(m->server_state) != shm::kServerReady) return false;
    memcpy(&out, &m->rest, sizeof out);  // written once, before the state went ready
    return true;
}

void report_window()
{
    shm::Shm *m = g_shm;
    if (!m) return;
    const ULONGLONG now = GetTickCount64();
    const double secs = r_start != 0 && now > r_start ? (double)(now - r_start) / 1000.0 : 0.0;
    r_start = now;
    const uint32_t state = shm::load_acquire(m->server_state);
    const uint32_t published = g_published.load(std::memory_order_relaxed);
    const uint32_t inferences = shm::load_relaxed(m->inferences);
    const uint32_t us_total = shm::load_relaxed(m->infer_us_total);
    const uint32_t heartbeat = shm::load_relaxed(m->heartbeat);
    const uint32_t lapped = shm::load_relaxed(m->samples_lapped);
    const uint32_t d_pub = published - r_published, d_inf = inferences - r_inferences;
    const uint32_t d_us = us_total - r_us_total, d_lapped = lapped - r_lapped;
    const bool alive = heartbeat != r_heartbeat;
    r_published = published, r_inferences = inferences, r_us_total = us_total, r_heartbeat = heartbeat;
    r_lapped = lapped;
    if (state != shm::kServerReady) {
        fatal("poser: the poser server left the ready state (%s: %s; see mc2vr_poser.log)", state_name(state),
              error_name(shm::load_relaxed(m->server_error)));
    }
    if (secs <= 0.0) return;  // first call: baselines only
    // Its heartbeat ticks at least every 100 ms while it runs.
    if (!alive) fatal("poser: the poser server stopped responding (no heartbeat for %.0f s)", secs);
    const char *conn = "connected";
    Body b;
    const bool have = latest(b);
    const int64_t lag = have ? g_last_grid.load(std::memory_order_relaxed) - b.grid : -1;
    MC2VR_LOG("poser: %s | published %u (%.1f/s) | inferences %u (%.1f/s), infer avg %.0f us last %u us | "
              "lag %lld grid samples | lapped %u | body seq %u flags 0x%x frames %u",
              conn, d_pub, d_pub / secs, d_inf, d_inf / secs, d_inf ? (double)d_us / d_inf : 0.0,
              shm::load_relaxed(m->infer_us_last), (long long)lag, d_lapped, have ? b.seq : 0, have ? b.flags : 0,
              have ? b.window_frames : 0);
    if (have) {
        const shm::Joint &pel = b.joint[0], &hd = b.joint[15], &wl = b.joint[20], &wr = b.joint[21];
        MC2VR_LOG("poser: body (STAGE) pelvis (%.2f, %.2f, %.2f) head joint (%.2f, %.2f, %.2f) wrists L (%.2f, %.2f, "
                  "%.2f) R (%.2f, %.2f, %.2f) feet y %.2f %.2f, scale %.3f",
                  pel.pos[0], pel.pos[1], pel.pos[2], hd.pos[0], hd.pos[1], hd.pos[2], wl.pos[0], wl.pos[1], wl.pos[2],
                  wr.pos[0], wr.pos[1], wr.pos[2], b.joint[10].pos[1], b.joint[11].pos[1], b.scale);
    }
}

} // namespace mc2vr::poser_link
