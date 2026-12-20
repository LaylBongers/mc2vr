// mc2vr_poser.exe: the poser server (docs/poser_server.md).
//
//   mc2vr_poser.exe --game-pid <pid> [--data <dir>]
//
// Started by the launcher (src/launcher/main.c) in the game's prefix, before
// the game resumes. Opens (or creates) the shared mapping
// (src/common/poser_shm.hpp), loads egoposer.weights and rest_joints.bin
// from <exe dir>\data\ (or --data), then for every batch of new tracking samples: feature
// window -> forward pass -> body -> seqlocked result. Exits when the game
// process does. Logs to <exe dir>\mc2vr_poser.log.

#include <windows.h>

#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "common/poser_shm.hpp"
#include "poser/body.hpp"
#include "poser/filter.hpp"
#include "poser/features.hpp"
#include "poser/files.hpp"
#include "poser/net.hpp"

using namespace mc2vr;
using namespace mc2vr::poser;
namespace shm = mc2vr::poser_shm;

namespace {

FILE *g_log;

void log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void log(const char *fmt, ...)
{
    SYSTEMTIME st;
    GetLocalTime(&st);
    char line[1024];
    int n = snprintf(line, sizeof line, "[%02u:%02u:%02u.%03u] ", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line + n, sizeof line - (size_t)n, fmt, ap);
    va_end(ap);
    if (g_log) {
        fputs(line, g_log);
        fputc('\n', g_log);
        fflush(g_log);
    }
}

int64_t qpc()
{
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return t.QuadPart;
}

double qpc_us(int64_t ticks)
{
    static const double f = [] {
        LARGE_INTEGER v;
        QueryPerformanceFrequency(&v);
        return (double)v.QuadPart;
    }();
    return (double)ticks * 1e6 / f;
}

std::wstring exe_dir()
{
    wchar_t p[MAX_PATH];
    const DWORD n = GetModuleFileNameW(nullptr, p, MAX_PATH);
    std::wstring s(p, n);
    const size_t slash = s.find_last_of(L'\\');
    return slash == std::wstring::npos ? L"." : s.substr(0, slash);
}

void fail(shm::Shm *m, uint32_t error)
{
    shm::store_relaxed(m->server_error, error);
    shm::store_release(m->server_state, shm::kServerFailed);
}

// The 10 s log window.
struct Stats {
    uint32_t samples = 0, lapped = 0, inferences = 0;
    double infer_us_sum = 0, infer_us_max = 0;
    int64_t start = 0;
    // EgoPoser's wrists against the fed ones (inferences whose hand is fully
    // tracked), STAGE metres: how far the network moved the hand it was given.
    uint32_t wrist_n[2] = {};
    double wrist_sum[2] = {}, wrist_max[2] = {};
    // The temporal filter's effect: the pelvis rotation's change between
    // consecutive inferences of a run, per 60 Hz sample step, deg, before and
    // after the filter.
    uint32_t pelvis_n = 0;
    double pelvis_raw_sum = 0, pelvis_filtered_sum = 0;
};

} // namespace

int wmain(int argc, wchar_t **argv)
{
    const std::wstring dir = exe_dir();
    g_log = _wfopen((dir + L"\\mc2vr_poser.log").c_str(), L"w");
    log("mc2vr poser server starting (pid=%lu)", GetCurrentProcessId());

    DWORD game_pid = 0;
    std::wstring data_dir = dir + L"\\data";
    for (int i = 1; i + 1 < argc; i++) {
        if (wcscmp(argv[i], L"--game-pid") == 0) game_pid = (DWORD)wcstoul(argv[i + 1], nullptr, 10);
        if (wcscmp(argv[i], L"--data") == 0) data_dir = argv[i + 1];
    }
    if (game_pid == 0) {
        log("fatal: no --game-pid (the launcher starts this server)");
        return 2;
    }
    // The game's lifetime is ours: wait on its handle.
    HANDLE game = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, game_pid);
    if (!game) {
        log("fatal: cannot open the game process %lu (%lu)", game_pid, GetLastError());
        return 2;
    }

    HANDLE mapping = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(shm::Shm),
                                        shm::kMappingName);
    const bool existed = GetLastError() == ERROR_ALREADY_EXISTS;
    auto *m = mapping ? static_cast<shm::Shm *>(MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(shm::Shm)))
                      : nullptr;
    HANDLE samples_event = CreateEventW(nullptr, FALSE, FALSE, shm::kSamplesEventName);
    // The launcher waits on this (or on our exit) before it resumes the game.
    HANDLE ready_event = CreateEventW(nullptr, TRUE, FALSE, shm::kReadyEventName);
    if (!m || !samples_event || !ready_event) {
        log("fatal: shared memory / event creation failed (%lu)", GetLastError());
        return 2;
    }
    if (existed && m->size != 0 && m->size != sizeof(shm::Shm)) {
        log("fatal: the shared mapping has size %u, expected %u (mismatched builds)", m->size,
            (unsigned)sizeof(shm::Shm));
        return 2;
    }
    m->magic = shm::kMagic, m->version = shm::kVersion, m->size = sizeof(shm::Shm);
    m->server_pid = GetCurrentProcessId();
    m->server_error = shm::kErrNone;
    m->threads = 1;
    shm::store_release(m->server_state, shm::kServerStarting);
    log("shared memory %s (%u bytes, protocol v%u); game pid %lu", existed ? "opened" : "created",
        (unsigned)sizeof(shm::Shm), shm::kVersion, game_pid);

    // A failure exits the server; the launcher sees the exit and aborts the launch.
    auto run_failed = [&](uint32_t error) {
        fail(m, error);
        return 1;
    };

    if (!cpu_supported()) {
        log("fatal: this CPU lacks AVX2/FMA, which the forward pass is built for");
        return run_failed(shm::kErrCpu);
    }

    const std::wstring weights_path = data_dir + L"\\egoposer.weights", rest_path = data_dir + L"\\rest_joints.bin";
    std::string err;
    std::vector<Tensor> tensors;
    Net net;
    if (!load_weights(weights_path, tensors, &err) || !net.load(tensors, &err)) {
        log("fatal: %ls: %s — run python3 tools/egoposer_export.py and ./launch.sh (README "
            "\"Full-body pose models\")",
            weights_path.c_str(), err.c_str());
        return run_failed(shm::kErrWeights);
    }
    tensors.clear();
    tensors.shrink_to_fit();
    Rest rest;
    if (!load_rest(rest_path, rest, &err)) {
        log("fatal: %ls: %s", rest_path.c_str(), err.c_str());
        return run_failed(shm::kErrRest);
    }
    log("loaded %ls and rest_joints.bin: template eye height %.4f m, head joint %.4f m; grip -> wrist offset "
        "L (%.4f, %.4f, %.4f) R (%.4f, %.4f, %.4f) m",
        weights_path.c_str(), rest.eye_height, rest.head_height, rest.grip_offset[0].x, rest.grip_offset[0].y,
        rest.grip_offset[0].z, rest.grip_offset[1].x, rest.grip_offset[1].y, rest.grip_offset[1].z);

    // Self-test: one pass on a still window (the first stream sample of a
    // standing player), timed.
    {
        Builder b;
        shm::Sample s{};
        s.flags = shm::kSampleGap;
        const float head[3] = {0, 1.7f, 0}, gl[3] = {-0.2f, 1.0f, -0.2f}, gr[3] = {0.2f, 1.0f, -0.2f};
        const float *p[3] = {head, gl, gr};
        for (int j = 0; j < 3; j++) {
            memcpy(s.pose[j].pos, p[j], 12);
            s.pose[j].rot[3] = 1;
            s.pose[j].flags = 0xF;
        }
        b.push(s);
        Window win;
        b.build(rest, 0, win);
        float root[6], pose[126];
        net.forward(win.feat, root, pose);  // warm
        const int64_t t0 = qpc();
        net.forward(win.feat, root, pose);
        const double us = qpc_us(qpc() - t0);
        bool finite = true;
        for (float v : root) finite = finite && std::isfinite(v);
        for (float v : pose) finite = finite && std::isfinite(v);
        if (!finite) {
            log("fatal: the forward pass produced non-finite output");
            return run_failed(shm::kErrSelfTest);
        }
        BodyPose body;
        solve_body(rest, root, pose, win, body);
        log("self-test: forward pass %.0f us (1 thread); standing still at eye height 1.70 m -> pelvis y %.3f, "
            "feet y %.3f %.3f",
            us, body.pos[0].y, body.pos[10].y, body.pos[11].y);
    }

    // The rest skeleton, for the carrier's retargeting.
    for (int i = 0; i < 22; i++) {
        m->rest.parent[i] = rest.parent[i];
        m->rest.joint[i][0] = (float)rest.joint[i].x;
        m->rest.joint[i][1] = (float)rest.joint[i].y;
        m->rest.joint[i][2] = (float)rest.joint[i].z;
    }
    m->rest.eye_height = (float)rest.eye_height;
    m->rest.head_height = (float)rest.head_height;
    for (int h = 0; h < 2; h++) {
        mat_to_quat(rest.grip_rot[h], m->rest.grip_to_wrist[h]);
        m->rest.grip_offset[h][0] = (float)rest.grip_offset[h].x;
        m->rest.grip_offset[h][1] = (float)rest.grip_offset[h].y;
        m->rest.grip_offset[h][2] = (float)rest.grip_offset[h].z;
    }
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
    shm::store_release(m->server_state, shm::kServerReady);
    SetEvent(ready_event);
    log("ready: waiting for tracking samples");

    Builder builder;
    Window win;
    BodyPose body;
    shm::Body out{};
    // The temporal filter runs per run of inferences: it restarts when the
    // window's real frames don't reach back to the previous inference (a gap).
    OneEuro6D filter;
    int64_t filtered_grid = 0;
    bool filtering = false;
    M3 prev_raw_pelvis, prev_pelvis;
    uint32_t next = shm::load_acquire(m->samples_written);  // only samples from now on
    uint32_t seq = 0, consumed_total = 0, lapped_total = 0;
    Stats st;
    st.start = qpc();
    float last_eye = -1;
    HANDLE waits[2] = {game, samples_event};
    for (;;) {
        const DWORD w = WaitForMultipleObjects(2, waits, FALSE, 100);
        if (w == WAIT_OBJECT_0) {
            log("game exited; server exits");
            break;
        }
        if (w == WAIT_FAILED) {
            log("fatal: wait failed (%lu)", GetLastError());
            return 1;
        }
        shm::store_relaxed(m->heartbeat, m->heartbeat + 1);

        // Every new sample, oldest first. A copy is good unless the writer
        // reached its slot again meanwhile (then it and older ones are lost:
        // the builder sees the grid jump as a gap).
        bool pushed = false;
        const uint32_t written = shm::load_acquire(m->samples_written);
        if (written - next > shm::kRingSize) {
            st.lapped += written - next - shm::kRingSize;
            lapped_total += written - next - shm::kRingSize;
            next = written - shm::kRingSize;
        }
        for (; next != written; next++) {
            shm::Sample s;
            memcpy(&s, &m->ring[next % shm::kRingSize], sizeof s);
            shm::fence_acquire();
            if (shm::load_relaxed(m->samples_written) - next >= shm::kRingSize) {
                st.lapped++;
                lapped_total++;
                continue;
            }
            builder.push(s);
            pushed = true;
            st.samples++;
            consumed_total++;
        }
        shm::store_relaxed(m->samples_consumed, consumed_total);
        shm::store_relaxed(m->samples_lapped, lapped_total);

        if (pushed) {
            const float eye = shm::load_float(m->player_eye_height);
            if (eye != last_eye) {
                log("player eye height %.3f m -> scale %.4f", eye, scale_for(rest, eye));
                last_eye = eye;
            }
            const int64_t t0 = qpc();
            builder.build(rest, eye, win);
            float root[6], pose[126];
            net.forward(win.feat, root, pose);
            const M3 raw_pelvis = transpose(kStageToAmass) * decode6d(root);
            const int64_t steps = win.grid - filtered_grid;
            const bool same_run = filtering && steps > 0 && (int64_t)win.frames > steps;
            if (!same_run) filter.reset();
            filter(root, pose, (double)steps / 60.0);
            filtering = true;
            filtered_grid = win.grid;
            solve_body(rest, root, pose, win, body);
            to_shm(body, raw_pelvis, win, ++seq, out);
            if (same_run) {
                st.pelvis_n++;
                st.pelvis_raw_sum += rotation_angle(prev_raw_pelvis, raw_pelvis) / (double)steps;
                st.pelvis_filtered_sum += rotation_angle(prev_pelvis, body.global[0]) / (double)steps;
            }
            prev_raw_pelvis = raw_pelvis;
            prev_pelvis = body.global[0];
            for (int h = 0; h < 2; h++) {
                if (win.hand_tracked[h] < 1.0) continue;
                const V3 fed = transpose(kStageToAmass) * win.wrist[h] * (1.0 / win.scale);
                const V3 d = body.pos[20 + h] - fed;
                const double e = std::sqrt(dot(d, d));
                st.wrist_n[h]++;
                st.wrist_sum[h] += e;
                if (e > st.wrist_max[h]) st.wrist_max[h] = e;
            }
            const double us = qpc_us(qpc() - t0);

            // seqlock: odd while writing
            const uint32_t s0 = shm::load_relaxed(m->body_seq);
            shm::store_relaxed(m->body_seq, s0 + 1);
            shm::fence_release();
            memcpy(&m->body, &out, sizeof out);
            shm::store_release(m->body_seq, s0 + 2);

            shm::store_relaxed(m->infer_us_last, (uint32_t)us);
            shm::store_relaxed(m->infer_us_total, m->infer_us_total + (uint32_t)us);
            shm::store_release(m->inferences, seq);
            st.inferences++;
            st.infer_us_sum += us;
            if (us > st.infer_us_max) st.infer_us_max = us;
        }

        if (qpc_us(qpc() - st.start) >= 10e6) {
            const double secs = qpc_us(qpc() - st.start) / 1e6;
            log("window %.1fs: samples %u (%.1f/s), lapped %u, inferences %u (%.1f/s), infer avg %.0f us max %.0f us",
                secs, st.samples, st.samples / secs, st.lapped, st.inferences, st.inferences / secs,
                st.inferences ? st.infer_us_sum / st.inferences : 0.0, st.infer_us_max);
            if (seq > 0) {
                const shm::Joint &pel = out.joint[0], &hd = out.joint[15];
                log("  last body: grid %lld, frames %u, flags 0x%x, scale %.3f | pelvis (%.2f, %.2f, %.2f) head joint "
                    "(%.2f, %.2f, %.2f) feet y %.2f %.2f",
                    (long long)out.grid, out.window_frames, out.flags, out.scale, pel.pos[0], pel.pos[1], pel.pos[2],
                    hd.pos[0], hd.pos[1], hd.pos[2], out.joint[10].pos[1], out.joint[11].pos[1]);
                log("  wrists vs fed (tracked hands): L avg %.1f max %.1f cm (%u) R avg %.1f max %.1f cm (%u)",
                    st.wrist_n[0] ? st.wrist_sum[0] / st.wrist_n[0] * 100 : 0.0, st.wrist_max[0] * 100, st.wrist_n[0],
                    st.wrist_n[1] ? st.wrist_sum[1] / st.wrist_n[1] * 100 : 0.0, st.wrist_max[1] * 100, st.wrist_n[1]);
                log("  filter: pelvis rotation change per sample raw avg %.4f filtered avg %.4f deg (%u steps)",
                    st.pelvis_n ? st.pelvis_raw_sum / st.pelvis_n * 57.29577951 : 0.0,
                    st.pelvis_n ? st.pelvis_filtered_sum / st.pelvis_n * 57.29577951 : 0.0, st.pelvis_n);
            }
            st = Stats{};
            st.start = qpc();
        }
    }
    shm::store_release(m->server_state, shm::kServerAbsent);
    UnmapViewOfFile(m);
    CloseHandle(mapping);
    CloseHandle(samples_event);
    CloseHandle(game);
    if (g_log) fclose(g_log);
    return 0;
}
