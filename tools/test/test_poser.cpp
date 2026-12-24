// The poser server's core (src/poser/) against the reference vectors from
// tools/egoposer_export.py (docs/poser_server.md "Tests"):
//   - the feature builder replaying the synthetic sample stream, against the
//     Python feature builder (tools/egoposer_features.py) at chosen samples;
//   - the forward pass on the reference windows, against PyTorch;
//   - the body (FK, back to STAGE), against the Python FK;
//   - the temporal filter (poser/filter.cpp) over every sample's inference,
//     against its Python twin (ef.OneEuro6D), and the filtered body;
//   - the filter on tools/egoposer_filter_fit.py's streams
//     (build/data/egoposer/filter_streams.bin, noisy and clean tracking through the
//     whole server path): the standing noise jitter reduced at least
//     kMinJitterFactor times, the lag on the motion streams at most kMaxLagMs,
//     and the fit's numbers reproduced;
//   - the time per forward pass.
// x86_64, run under Wine from the repo root:
//   cmake --build build/win64 --target mc2vr_poser_test && wine build/win64/bin/mc2vr_poser_test.exe build/data/egoposer
// Exit code 0 = every check within its tolerance.

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "common/poser_shm.hpp"
#include "poser/body.hpp"
#include "poser/features.hpp"
#include "poser/filter.hpp"
#include "poser/files.hpp"
#include "poser/net.hpp"

using namespace mc2vr;
using namespace mc2vr::poser;

namespace {

struct Case {
    uint32_t index, flags, frames;
    const float *feat, *root, *pose, *global, *local, *pos;
    const float *froot, *fpose, *fglobal, *flocal, *fpos;  // after the temporal filter
};

// The filter's bounds on the fit's streams (docs/poser_server.md "Temporal filter").
constexpr double kMinJitterFactor = 5.0;  // standing: noise jitter raw / filtered (fit: 5.5)
constexpr double kMaxLagMs = 20.0;        // walking, reaching: lag on the clean output (fit: 18, 17)

// The server path over one sample stream: builder, network and (when
// `filtered`) the filter, restarted as main.cpp does, every sample inferred.
// Out: the 6D per measured inference (from `warm` on), 132 floats each.
void run_stream(const Rest &rest, Net &net, const poser_shm::Sample *s, uint32_t n, uint32_t warm, float eye,
                bool filtered, std::vector<float> &out)
{
    Builder b;
    Window win;
    OneEuro6D filter;
    int64_t filtered_grid = 0;
    bool filtering = false;
    float root[6], pose[126];
    out.clear();
    for (uint32_t i = 0; i < n; i++) {
        b.push(s[i]);
        b.build(rest, eye, win);
        net.forward(win.feat, root, pose);
        const int64_t steps = win.grid - filtered_grid;
        if (!(filtering && steps > 0 && (int64_t)win.frames > steps)) filter.reset();
        if (filtered) filter(root, pose, (double)steps / 60.0);
        filtering = true;
        filtered_grid = win.grid;
        if (i < warm) continue;
        out.insert(out.end(), root, root + 6);
        out.insert(out.end(), pose, pose + 126);
    }
}

// Rotations of a 6D stream (n x 22).
std::vector<M3> rotations(const std::vector<float> &e)
{
    std::vector<M3> r(e.size() / 6);
    for (size_t i = 0; i < r.size(); i++) r[i] = decode6d(&e[i * 6]);
    return r;
}

// The noise jitter (tools/egoposer_filter_fit.py noise_jitter): the mean
// frame-to-frame change of the rotation from c to n, deg; joints [j0, j1).
double noise_jitter(const std::vector<M3> &n, const std::vector<M3> &c, int j0, int j1)
{
    const size_t frames = n.size() / 22;
    double sum = 0;
    size_t count = 0;
    for (size_t t = 1; t < frames; t++) {
        for (int j = j0; j < j1; j++) {
            const M3 d1 = transpose(c[t * 22 + j]) * n[t * 22 + j];
            const M3 d0 = transpose(c[(t - 1) * 22 + j]) * n[(t - 1) * 22 + j];
            sum += rotation_angle(d0, d1);
            count++;
        }
    }
    return sum / (double)count * 57.29577951308232;
}

// The filter's lag on a clean stream (tools/egoposer_filter_fit.py lag_ms):
// the shift s minimising |f(t) - c(t - s)|, c interpolated linearly, ms.
double lag_ms(const std::vector<float> &f, const std::vector<float> &c)
{
    const size_t frames = c.size() / 132, lo = 12;
    double best = 1e300, best_s = 0;
    for (int k = 0; k <= 200; k++) {
        const double s = k * 0.0005 * 60.0;  // in frames
        double e = 0;
        size_t count = 0;
        for (size_t t = lo; t < frames; t++) {
            const double ts = (double)t - s;
            if (ts < 0) continue;
            const size_t i0 = (size_t)ts;
            const double u = ts - (double)i0;
            const size_t i1 = i0 + 1 < frames ? i0 + 1 : i0;
            for (int d = 0; d < 132; d++) {
                const double v = c[i0 * 132 + d] * (1 - u) + c[i1 * 132 + d] * u - f[t * 132 + d];
                e += v * v;
            }
            count++;
        }
        e /= (double)count;
        if (e < best) best = e, best_s = k * 0.5;
    }
    return best_s;
}

double max_abs_diff(const float *a, const float *b, int n)
{
    double m = 0;
    for (int i = 0; i < n; i++) m = std::max(m, (double)std::fabs(a[i] - b[i]));
    return m;
}

double max_abs(const float *a, int n)
{
    double m = 0;
    for (int i = 0; i < n; i++) m = std::max(m, (double)std::fabs(a[i]));
    return m;
}

double now_us()
{
    LARGE_INTEGER t, f;
    QueryPerformanceCounter(&t);
    QueryPerformanceFrequency(&f);
    return (double)t.QuadPart * 1e6 / (double)f.QuadPart;
}

} // namespace

int wmain(int argc, wchar_t **argv)
{
    const std::wstring dir = argc > 1 ? argv[1] : L"build/data/egoposer";
    if (!cpu_supported()) {
        printf("SKIP: this CPU lacks AVX2/FMA\n");
        return 1;
    }
    std::string err;
    std::vector<Tensor> tensors;
    Rest rest;
    if (!load_weights(dir + L"/egoposer.weights", tensors, &err)) {
        printf("FAIL: egoposer.weights: %s (run python3 tools/egoposer_export.py)\n", err.c_str());
        return 1;
    }
    if (!load_rest(dir + L"/rest_joints.bin", rest, &err)) {
        printf("FAIL: rest_joints.bin: %s\n", err.c_str());
        return 1;
    }
    Net net;
    if (!net.load(tensors, &err)) {
        printf("FAIL: weights: %s\n", err.c_str());
        return 1;
    }
    std::vector<uint8_t> ref;
    uint32_t ref_version = 0;
    if (read_file(dir + L"/reference.bin", ref) && ref.size() >= 32) memcpy(&ref_version, &ref[8], 4);
    if (ref.size() < 32 || memcmp(ref.data(), "MC2EGORF", 8) != 0 || ref_version != 2) {
        printf("FAIL: reference.bin missing or not version 2 (run python3 -I tools/egoposer_export.py)\n");
        return 1;
    }
    uint32_t n_samples, n_cases;
    float eye_height;
    memcpy(&n_samples, &ref[12], 4);
    memcpy(&n_cases, &ref[16], 4);
    memcpy(&eye_height, &ref[20], 4);
    std::vector<poser_shm::Sample> samples(n_samples);
    memcpy(samples.data(), &ref[32], sizeof(poser_shm::Sample) * n_samples);
    std::vector<Case> cases;
    size_t off = 32 + sizeof(poser_shm::Sample) * n_samples;
    const size_t case_size = 16 + 4 * (80 * 60 + 2 * (6 + 126 + 22 * 9 * 2 + 22 * 3));
    if (ref.size() != off + case_size * n_cases) {
        printf("FAIL: reference.bin size\n");
        return 1;
    }
    for (uint32_t c = 0; c < n_cases; c++, off += case_size) {
        Case k;
        memcpy(&k.index, &ref[off], 4);
        memcpy(&k.flags, &ref[off + 4], 4);
        memcpy(&k.frames, &ref[off + 8], 4);
        const float *f = reinterpret_cast<const float *>(&ref[off + 16]);
        k.feat = f, f += 80 * 60;
        k.root = f, f += 6;
        k.pose = f, f += 126;
        k.global = f, f += 22 * 9;
        k.local = f, f += 22 * 9;
        k.pos = f, f += 22 * 3;
        k.froot = f, f += 6;
        k.fpose = f, f += 126;
        k.fglobal = f, f += 22 * 9;
        k.flocal = f, f += 22 * 9;
        k.fpos = f;
        cases.push_back(k);
    }
    printf("reference: %u samples, %u cases, player eye height %.2f m; template eye height %.4f m\n", n_samples,
           n_cases, eye_height, rest.eye_height);

    double worst_feat = 0, worst_net_abs = 0, worst_net_rel = 0, worst_e2e_rel = 0, worst_rot = 0, worst_pos = 0;
    int bad_flags = 0;
    float root[6], pose[126];
    float out[132], refout[132];

    // Network on every reference window (PyTorch's features).
    for (const Case &k : cases) {
        net.forward(k.feat, root, pose);
        memcpy(out, root, sizeof root), memcpy(out + 6, pose, sizeof pose);
        memcpy(refout, k.root, 24), memcpy(refout + 6, k.pose, 504);
        const double a = max_abs_diff(out, refout, 132), r = a / max_abs(refout, 132);
        worst_net_abs = std::max(worst_net_abs, a);
        worst_net_rel = std::max(worst_net_rel, r);
    }

    // Feature builder + network + body, replaying the stream; the temporal
    // filter over every sample's inference (as main.cpp runs it).
    Builder b;
    Window win;
    OneEuro6D filter;
    int64_t filtered_grid = 0;
    bool filtering = false;
    double worst_filter = 0, worst_frot = 0, worst_fpos = 0;
    for (uint32_t i = 0; i < n_samples; i++) {
        b.push(samples[i]);
        b.build(rest, eye_height, win);
        float froot[6], fpose[126];
        net.forward(win.feat, froot, fpose);
        const int64_t steps = win.grid - filtered_grid;
        if (!(filtering && steps > 0 && (int64_t)win.frames > steps)) filter.reset();
        filter(froot, fpose, (double)steps / 60.0);
        filtering = true;
        filtered_grid = win.grid;
        for (const Case &k : cases) {
            if (k.index != i) continue;
            float fo[132], fr[132];
            memcpy(fo, froot, 24), memcpy(fo + 6, fpose, 504);
            memcpy(fr, k.froot, 24), memcpy(fr + 6, k.fpose, 504);
            worst_filter = std::max(worst_filter, max_abs_diff(fo, fr, 132) / max_abs(fr, 132));
            BodyPose fb;
            solve_body(rest, froot, fpose, win, fb);
            for (int j = 0; j < 22; j++) {
                for (int e = 0; e < 9; e++) {
                    worst_frot = std::max(worst_frot, std::fabs(fb.global[j].m[e / 3][e % 3] - k.fglobal[j * 9 + e]));
                    worst_frot = std::max(worst_frot, std::fabs(fb.local[j].m[e / 3][e % 3] - k.flocal[j * 9 + e]));
                }
                const V3 p = fb.pos[j];
                worst_fpos = std::max({worst_fpos, std::fabs(p.x - k.fpos[j * 3]), std::fabs(p.y - k.fpos[j * 3 + 1]),
                                       std::fabs(p.z - k.fpos[j * 3 + 2])});
            }
            const double fe = max_abs_diff(win.feat, k.feat, 80 * 60);
            worst_feat = std::max(worst_feat, fe);
            if (win.flags != k.flags || win.frames != k.frames) {
                printf("  sample %u: flags %u/%u frames %u/%u (ours/reference)\n", i, win.flags, k.flags, win.frames,
                       k.frames);
                bad_flags++;
            }
            net.forward(win.feat, root, pose);
            memcpy(out, root, sizeof root), memcpy(out + 6, pose, sizeof pose);
            memcpy(refout, k.root, 24), memcpy(refout + 6, k.pose, 504);
            worst_e2e_rel = std::max(worst_e2e_rel, max_abs_diff(out, refout, 132) / max_abs(refout, 132));
            BodyPose body;
            solve_body(rest, root, pose, win, body);
            double rot = 0, pos = 0;
            for (int j = 0; j < 22; j++) {
                for (int e = 0; e < 9; e++) {
                    rot = std::max(rot, std::fabs(body.global[j].m[e / 3][e % 3] - k.global[j * 9 + e]));
                    rot = std::max(rot, std::fabs(body.local[j].m[e / 3][e % 3] - k.local[j * 9 + e]));
                }
                const V3 p = body.pos[j];
                pos = std::max({pos, std::fabs(p.x - k.pos[j * 3]), std::fabs(p.y - k.pos[j * 3 + 1]),
                                std::fabs(p.z - k.pos[j * 3 + 2])});
            }
            worst_rot = std::max(worst_rot, rot);
            worst_pos = std::max(worst_pos, pos);
            printf("  sample %3u: frames %2u flags %2u | features %.2e | e2e rel %.2e | rot %.2e pos %.2e m\n", i,
                   win.frames, win.flags, fe, max_abs_diff(out, refout, 132) / max_abs(refout, 132), rot, pos);
        }
    }

    // The filter on the fit's streams.
    bool filter_ok = true;
    std::vector<uint8_t> fs;
    if (!read_file(dir + L"/filter_streams.bin", fs) || fs.size() < 36 || memcmp(fs.data(), "MC2EGOFL", 8) != 0) {
        printf("FAIL: filter_streams.bin missing or bad (run python3 -I tools/egoposer_filter_fit.py)\n");
        return 1;
    }
    uint32_t n_streams, per_stream;
    float fs_eye, fit_fc, fit_beta;
    memcpy(&n_streams, &fs[12], 4);
    memcpy(&per_stream, &fs[16], 4);
    memcpy(&fs_eye, &fs[20], 4);
    memcpy(&fit_fc, &fs[24], 4);
    memcpy(&fit_beta, &fs[28], 4);
    printf("filter streams: %u x %u samples; fit min_cutoff %.3f Hz beta %.3f, the server's %.3f / %.3f\n", n_streams,
           per_stream, fit_fc, fit_beta, kFilterMinCutoff, kFilterBeta);
    size_t fo = 32;
    const size_t stream_size = 16 + 8 * 4 + 2 * sizeof(poser_shm::Sample) * per_stream;
    if (fs.size() != 32 + stream_size * n_streams) {
        printf("FAIL: filter_streams.bin size\n");
        return 1;
    }
    for (uint32_t k = 0; k < n_streams; k++, fo += stream_size) {
        char name[17] = {};
        memcpy(name, &fs[fo], 16);
        float fit[8];  // clean, raw, filtered jitter; noise jitter raw, filtered; pelvis raw, filtered; lag
        memcpy(fit, &fs[fo + 16], sizeof fit);
        const auto *ss = reinterpret_cast<const poser_shm::Sample *>(&fs[fo + 48]);
        std::vector<float> rn, rc, fn, fc;
        const uint32_t warm = 80;
        const poser_shm::Sample *noisy = ss, *clean = ss + per_stream;
        run_stream(rest, net, noisy, per_stream, warm, fs_eye, false, rn);
        run_stream(rest, net, clean, per_stream, warm, fs_eye, false, rc);
        run_stream(rest, net, noisy, per_stream, warm, fs_eye, true, fn);
        run_stream(rest, net, clean, per_stream, warm, fs_eye, true, fc);
        {
            const auto Rn = rotations(rn), Rc = rotations(rc), Fn = rotations(fn), Fc = rotations(fc);
            const double nj_raw = noise_jitter(Rn, Rc, 0, 22), nj_f = noise_jitter(Fn, Fc, 0, 22);
            const double pj_raw = noise_jitter(Rn, Rc, 0, 1), pj_f = noise_jitter(Fn, Fc, 0, 1);
            const double lag = lag_ms(fc, rc);
            const bool stand = strcmp(name, "stand") == 0;
            const bool repro = std::fabs(nj_raw - fit[3]) <= 0.05 * fit[3] && std::fabs(nj_f - fit[4]) <= 0.05 * fit[4] &&
                               std::fabs(lag - fit[7]) <= 1.5;
            const bool bound = stand ? nj_raw / nj_f >= kMinJitterFactor && pj_raw / pj_f >= kMinJitterFactor
                                     : lag <= kMaxLagMs;
            filter_ok = filter_ok && repro && bound;
            printf("  %-5s noise jitter %.4f -> %.4f deg (x%.1f; fit %.4f -> %.4f), pelvis %.4f -> %.4f (x%.1f) | lag "
                   "%.1f ms (fit %.1f) | %s%s\n",
                   name, nj_raw, nj_f, nj_raw / nj_f, fit[3], fit[4], pj_raw, pj_f, pj_raw / pj_f, lag, fit[7],
                   bound ? "within bound" : "OUT OF BOUND", repro ? "" : ", fit NOT reproduced");
        }
    }

    // Time per forward pass.
    std::vector<double> t;
    for (int i = 0; i < 20; i++) net.forward(cases[0].feat, root, pose);  // warm
    for (int i = 0; i < 600; i++) {
        const double t0 = now_us();
        net.forward(cases[i % cases.size()].feat, root, pose);
        t.push_back(now_us() - t0);
    }
    std::sort(t.begin(), t.end());
    double mean = 0;
    for (double v : t) mean += v;
    mean /= (double)t.size();

    const bool ok = worst_feat <= 1e-5 && worst_net_rel <= 1e-4 && worst_e2e_rel <= 1e-4 && worst_rot <= 1e-4 &&
                    worst_pos <= 1e-4 && bad_flags == 0 && worst_filter <= 1e-4 && worst_frot <= 1e-4 &&
                    worst_fpos <= 1e-4 && filter_ok;
    printf("features (C++ vs Python):     max abs %.3e (tolerance 1e-5)\n", worst_feat);
    printf("network  (C++ vs PyTorch):    max abs %.3e, max rel %.3e (tolerance 1e-4 rel)\n", worst_net_abs,
           worst_net_rel);
    printf("end to end (our features):    max rel %.3e\n", worst_e2e_rel);
    printf("body     (C++ vs Python FK):  rotation entries %.3e, positions %.3e m (tolerance 1e-4)\n", worst_rot,
           worst_pos);
    printf("flag/frame mismatches:        %d\n", bad_flags);
    printf("filter   (C++ vs Python):     max rel %.3e; filtered body rotation entries %.3e, positions %.3e m "
           "(tolerance 1e-4)\n", worst_filter, worst_frot, worst_fpos);
    printf("filter on the fit's streams:  %s (standing noise jitter >= x%.0f, motion lag <= %.0f ms)\n",
           filter_ok ? "ok" : "FAILED", kMinJitterFactor, kMaxLagMs);
    printf("forward pass, 1 thread:       mean %.0f us, min %.0f, median %.0f, p99 %.0f, max %.0f (%zu runs)\n", mean,
           t.front(), t[t.size() / 2], t[t.size() * 99 / 100], t.back(), t.size());
    printf("%s\n", ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
