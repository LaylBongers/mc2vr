// The tracked body's timing (src/carrier/vr/body_timing.cpp, docs/full_body.md
// "Temporal handling"), offline: the served bodies evaluated at a frame's
// display time.
//   - exact at the bodies' own times;
//   - monotonic between two bodies (a joint turning and moving one way);
//   - past the newest body: carried on by the last interval's velocity,
//     ramped to rest over one 60 Hz interval, never further;
//   - a discontinuity (a gap restarting the window, a server restart) clears
//     the history, so nothing is interpolated across it; a skipped inference
//     within the run is not a discontinuity; the same body again changes
//     nothing.
// i386, run under Wine:
//   cmake --build build/win32 --target mc2vr_body_timing_test && wine build/win32/bin/mc2vr_body_timing_test.exe

#include <cmath>
#include <algorithm>
#include <cstdio>

#include "vr/body_timing.hpp"

static int g_fail = 0;
#define CHECK(cond, ...)                                                          \
    do {                                                                          \
        if (!(cond)) {                                                            \
            g_fail++;                                                             \
            std::printf("FAIL %s:%d %s: ", __FILE__, __LINE__, #cond);            \
            std::printf(__VA_ARGS__);                                             \
            std::printf("\n");                                                    \
        }                                                                         \
    } while (0)

using namespace mc2vr;
using namespace mc2vr::body_timing;

namespace {

constexpr double kRadPerS = 2.0;   // the test joint's turn rate
constexpr double kMPerS = 1.1;     // the test joint's speed (x)

// The rotation angle about +Y of q (q a yaw), radians.
double yaw_angle(math::Quat q) { return 2.0 * std::atan2((double)q.y, (double)q.w); }

// Body n of a run started at grid g0: every joint turns about +Y at
// kRadPerS and moves along +x at kMPerS, so a joint's state is linear in time.
BodySample body(int64_t g0, int64_t n, uint32_t seq, uint32_t frames_at_start = 1)
{
    BodySample b;
    b.grid = g0 + n;
    b.time = b.grid * 50000000 / 3;
    b.seq = seq;
    const int64_t f = (int64_t)frames_at_start + n;
    b.window_frames = (uint32_t)(f < (int64_t)poser_shm::kWindowFrames ? f : poser_shm::kWindowFrames);
    const double t = (double)n / 60.0;
    for (int j = 0; j < kJoints; j++) {
        b.rot[j] = math::quat_yaw((float)(0.1 * j + kRadPerS * t));
        b.pos[j] = {(float)(0.01 * j + kMPerS * t), 1.0f, 0.0f};
    }
    return b;
}

double max_rot_err(const Resampled &r, const BodySample &b)
{
    double e = 0;
    for (int j = 0; j < kJoints; j++) {
        const math::Quat d = math::conj(r.rot[j]) * b.rot[j];
        e = std::fmax(e, 2.0 * std::asin(std::fmin(1.0, std::sqrt((double)d.x * d.x + d.y * d.y + d.z * d.z))));
    }
    return e;
}

double max_pos_err(const Resampled &r, const BodySample &b)
{
    double e = 0;
    for (int j = 0; j < kJoints; j++) e = std::fmax(e, (double)math::length(r.pos[j] - b.pos[j]));
    return e;
}

} // namespace

int main()
{
    // A run of bodies, one per grid step, with one skipped inference (grid 5).
    BodyHistory h;
    const int64_t g0 = 1000;
    uint32_t seq = 1;
    int64_t ns[] = {0, 1, 2, 3, 4, 6, 7, 8};
    for (int64_t n : ns) {
        const bool fresh = h.push(body(g0, n, seq++));
        CHECK(fresh == (n == 0), "body %lld: push returned %d", (long long)n, fresh);
    }
    CHECK(!h.push(body(g0, 8, seq - 1)), "the same body again is ignored");

    // 1. Exact at the bodies' own times (the history keeps the last 8).
    double worst_r = 0, worst_p = 0;
    for (int64_t n : ns) {
        Resampled r;
        const BodySample b = body(g0, n, 0);
        h.evaluate(b.time, r);
        worst_r = std::fmax(worst_r, max_rot_err(r, b));
        worst_p = std::fmax(worst_p, max_pos_err(r, b));
    }
    CHECK(worst_r < 1e-5 && worst_p < 1e-6, "at body times: rotation %.2e rad, position %.2e m", worst_r, worst_p);
    std::printf("exact at body times: rotation %.1e rad, position %.1e m\n", worst_r, worst_p);

    // 2. Monotonic between bodies (across the skipped inference too), and on
    //    the line the bodies lie on.
    {
        const int64_t t0 = body(g0, 0, 0).time, t1 = body(g0, 8, 0).time;
        double prev_a = -1e9, prev_x = -1e9, worst_line = 0;
        bool mono = true;
        for (int64_t t = t0; t <= t1; t += 1000000) {  // 1 ms steps
            Resampled r;
            h.evaluate(t, r);
            const double a = yaw_angle(r.rot[3]), x = r.pos[3].x;
            mono = mono && a >= prev_a - 1e-6 && x >= prev_x - 1e-7;
            prev_a = a, prev_x = x;
            const double s = (double)(t - t0) * 1e-9;
            worst_line = std::fmax(worst_line, std::fabs(x - (0.03 + kMPerS * s)));
            worst_line = std::fmax(worst_line, std::fabs(a - (0.3 + kRadPerS * s)));  // slerp: constant rate
        }
        CHECK(mono, "not monotonic between bodies");
        CHECK(worst_line < 1e-5, "between bodies: off the bodies' line by %.2e (m, rad)", worst_line);
        std::printf("between bodies: monotonic, on the line within %.1e (m, rad)\n", worst_line);
    }

    // 3. Past the newest body: displacement v (h - h^2 / 2H), at most v H / 2
    //    at h >= H, never more; the reported carry never exceeds H.
    {
        const BodySample last = body(g0, 8, 0);
        const double H = (double)kMaxExtrapolationNs * 1e-9;
        double worst = 0, furthest = 0;
        int64_t max_carry = 0;
        bool bounded = true;
        for (int64_t dt = 0; dt <= 3 * kGridNs; dt += 500000) {
            Resampled r;
            h.evaluate(last.time + dt, r);
            const double hh = std::fmin((double)dt * 1e-9, H);
            const double want = last.pos[3].x + kMPerS * (hh - hh * hh / (2.0 * H));
            worst = std::fmax(worst, std::fabs(r.pos[3].x - want));
            furthest = std::fmax(furthest, r.pos[3].x - last.pos[3].x);
            max_carry = r.extrapolated_ns > max_carry ? r.extrapolated_ns : max_carry;
            bounded = bounded && r.extrapolated_ns <= kMaxExtrapolationNs && r.offset_ns == dt;
            const double a = yaw_angle(r.rot[3]) - yaw_angle(last.rot[3]);
            worst = std::fmax(worst, std::fabs(a - kRadPerS * (hh - hh * hh / (2.0 * H))) * 0.1);  // rad -> ~m scale
        }
        CHECK(worst < 1e-5, "extrapolation off the ramped velocity by %.2e", worst);
        CHECK(bounded && furthest <= kMPerS * H / 2 + 1e-6, "extrapolation unbounded: %.4f m (cap %.4f), carry %lld ns",
              furthest, kMPerS * H / 2, (long long)max_carry);
        std::printf("past the newest: ramped velocity within %.1e, furthest %.2f mm (cap v*H/2 = %.2f mm), carry <= "
                    "%.1f ms\n", worst, furthest * 1000, kMPerS * H / 2 * 1000, (double)max_carry / 1e6);
    }

    // 4. A gap: the window restarts (1 frame) at a later grid. The history
    //    holds only the new body: a time between the old and the new body
    //    gives the new one, nothing interpolated across.
    {
        const BodySample gap = body(g0 + 40, 0, seq++, 1);
        CHECK(h.push(gap), "a gap must restart the history");
        Resampled r;
        h.evaluate(body(g0, 8, 0).time + 5 * kGridNs, r);
        CHECK(max_rot_err(r, gap) < 1e-6 && max_pos_err(r, gap) < 1e-7, "across a gap: interpolated (%.2e m)",
              max_pos_err(r, gap));
        // The run continues from the gap: interpolation again.
        CHECK(!h.push(body(g0 + 40, 1, seq++, 1)), "the body after a gap continues its run");
        Resampled m;
        const int64_t mid = (body(g0 + 40, 0, 0).time + body(g0 + 40, 1, 0).time) / 2;
        h.evaluate(mid, m);
        CHECK(std::fabs(m.pos[0].x - (float)(kMPerS / 120.0)) < 1e-6, "after a gap: midpoint %.6f", m.pos[0].x);
        // A server restart: a later grid whose window didn't grow by the step.
        BodySample restart = body(g0 + 40, 3, seq++, 1);
        restart.window_frames = 80;
        CHECK(h.push(restart), "a body whose window doesn't match the grid step must restart the history");
        // An earlier grid (a stale body) restarts too.
        CHECK(h.push(body(g0, 2, seq++, 1)), "a body from an earlier grid must restart the history");
        // A full window keeps continuing.
        BodyHistory full;
        full.push(body(g0, 100, 1, 1));
        CHECK(!full.push(body(g0, 101, 2, 1)), "a full window continues");
        std::printf("discontinuities: a gap, a server restart and an earlier grid restart the history; a skipped "
                    "inference and a full window continue\n");
    }

    // The jitter buffer: frames at 90 Hz, bodies arriving on the 60 Hz grid
    // with the live lag pattern (the display time 11-28 ms past the newest
    // body). Evaluated at display time - delay, no frame may be past the
    // newest body once the window has seen the lag.
    {
        PlaybackDelay d;
        const int64_t frame = 1000000000ll / 90;
        int64_t past = 0, beyond = 0, worst_drop = 0, prev = 0;
        uint32_t rng = 12345;
        for (int f = 0; f < 900; f++) {
            const int64_t t = 5000000000ll + f * frame;
            rng = rng * 1664525u + 1013904223u;
            // The newest body: the last grid time at or before t - 11 ms, minus up to 0..6 ms of jitter.
            const int64_t newest = ((t - 11000000) / kGridNs) * kGridNs - (int64_t)((rng >> 8) % 6000000);
            const int64_t delay = d.update(t, t - newest);
            if (f >= PlaybackDelay::kWindowFrames && t - delay > newest) {
                past++;
                beyond = std::max(beyond, t - delay - newest);
            }
            if (f > 0 && delay < prev) worst_drop = std::max(worst_drop, prev - delay);
            prev = delay;
        }
        CHECK(past == 0, "steady lag: %lld frames past the newest body (max %.2f ms)", (long long)past, beyond / 1e6);
        // A spike: the delay covers it at once.
        const int64_t t0 = 5000000000ll + 900 * frame;
        const int64_t spike = d.update(t0, 49000000);
        CHECK(spike >= 49000000 + PlaybackDelay::kMarginNs, "a 49 ms lag spike isn't covered at once (%.2f ms)", spike / 1e6);
        // Then it falls back no faster than kFallRate of real time.
        int64_t prev_delay = spike, fastest = 0;
        for (int f = 1; f <= 300; f++) {
            const int64_t t = t0 + f * frame;
            const int64_t delay = d.update(t, 20000000);
            fastest = std::max(fastest, prev_delay - delay);
            prev_delay = delay;
        }
        CHECK(fastest <= (int64_t)(frame * PlaybackDelay::kFallRate) + 1, "the delay fell %.3f ms in a frame", fastest / 1e6);
        CHECK(prev_delay <= 20000000 + PlaybackDelay::kMarginNs + 1, "the delay didn't come back down (%.2f ms)", prev_delay / 1e6);
        std::printf("jitter buffer: no frame past the newest body at the live lag pattern; a 49 ms spike covered at once "
                    "(%.1f ms); falling at most %.3f ms per frame\n", spike / 1e6, fastest / 1e6);
    }

    std::printf("%s (%d failures)\n", g_fail == 0 ? "PASS" : "FAIL", g_fail);
    return g_fail == 0 ? 0 : 1;
}
