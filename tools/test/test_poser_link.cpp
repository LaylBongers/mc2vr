// The carrier <-> poser server path end to end, across the architectures:
// this i386 exe plays the carrier (vr/poser_link.cpp, the real module) and a
// stand-in game process; the real x86_64 mc2vr_poser.exe serves it over the
// named shared memory (docs/poser_server.md "Tests"). Checks:
//   - the server comes up ready and exposes the rest skeleton, with the grip
//     -> wrist mapping of rest_joints.bin (the carrier's only source of it);
//   - the reference sample stream (build/data/egoposer/reference.bin) published
//     through poser_link, one sample at a time (each waits for its body, so
//     the server infers every sample as the reference's filter run assumes),
//     yields for its last sample the reference body after the temporal
//     filter, and the unfiltered pelvis rotation beside it;
//   - the server exits when the "game" exits.
// Run under Wine from the repo root, after both builds:
//   cmake --build build/win32 --target mc2vr_poser_link_test && \
//   wine build/win32/bin/mc2vr_poser_link_test.exe build/win64/bin/mc2vr_poser.exe build/data/egoposer

#include <windows.h>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "log.hpp"
#include "vr/poser_link.hpp"
#include "vr/vec_math.hpp"

using namespace mc2vr;

namespace {

// A full Windows path (CreateProcess wants backslashes).
std::wstring full_path(const char *s)
{
    wchar_t w[MAX_PATH], f[MAX_PATH];
    MultiByteToWideChar(CP_UTF8, 0, s, -1, w, MAX_PATH);
    for (wchar_t *c = w; *c; c++)
        if (*c == L'/') *c = L'\\';
    return GetFullPathNameW(w, MAX_PATH, f, nullptr) ? f : w;
}

HANDLE spawn(const std::wstring &cmd)
{
    STARTUPINFOW si{};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi{};
    std::wstring c = cmd;
    if (!CreateProcessW(nullptr, c.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) return nullptr;
    CloseHandle(pi.hThread);
    return pi.hProcess;
}

// q (xyzw) -> row-major 3x3
void quat_mat(const float *q, double m[9])
{
    const double x = q[0], y = q[1], z = q[2], w = q[3];
    const double r[9] = {1 - 2 * (y * y + z * z), 2 * (x * y - z * w),     2 * (x * z + y * w),
                         2 * (x * y + z * w),     1 - 2 * (x * x + z * z), 2 * (y * z - x * w),
                         2 * (x * z - y * w),     2 * (y * z + x * w),     1 - 2 * (x * x + y * y)};
    memcpy(m, r, sizeof r);
}

} // namespace

int main(int argc, char **argv)
{
    if (argc >= 2 && strcmp(argv[1], "--idle") == 0) {  // the stand-in game
        Sleep(INFINITE);
        return 0;
    }
    if (argc < 3) {
        printf("usage: %s <mc2vr_poser.exe> <build/data/egoposer>\n", argv[0]);
        return 2;
    }
    log_init();
    const std::wstring server = full_path(argv[1]), data = full_path(argv[2]);

    // reference stream
    std::vector<uint8_t> ref;
    {
        FILE *f = _wfopen((data + L"/reference.bin").c_str(), L"rb");
        if (!f) {
            printf("FAIL: no reference.bin (run python3 tools/egoposer_export.py)\n");
            return 1;
        }
        uint8_t buf[65536];
        size_t n;
        while ((n = fread(buf, 1, sizeof buf, f)) > 0) ref.insert(ref.end(), buf, buf + n);
        fclose(f);
    }
    uint32_t n_samples, n_cases;
    float eye;
    memcpy(&n_samples, &ref[12], 4);
    memcpy(&n_cases, &ref[16], 4);
    memcpy(&eye, &ref[20], 4);
    uint32_t ref_version;
    memcpy(&ref_version, &ref[8], 4);
    if (ref_version != 2) {
        printf("FAIL: reference.bin is version %u, not 2 (run python3 -I tools/egoposer_export.py)\n", ref_version);
        return 1;
    }
    std::vector<poser_shm::Sample> samples(n_samples);
    memcpy(samples.data(), &ref[32], sizeof(poser_shm::Sample) * n_samples);
    const size_t case_size = 16 + 4 * (80 * 60 + 2 * (6 + 126 + 22 * 9 * 2 + 22 * 3));
    const uint8_t *last_case = nullptr;
    for (uint32_t c = 0; c < n_cases; c++) {
        const uint8_t *p = &ref[32 + sizeof(poser_shm::Sample) * n_samples + case_size * c];
        uint32_t idx;
        memcpy(&idx, p, 4);
        if (idx == n_samples - 1) last_case = p;
    }
    if (!last_case) {
        printf("FAIL: reference.bin has no case for its last sample\n");
        return 1;
    }

    // stand-in game, then the server watching it
    wchar_t self[MAX_PATH];
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    HANDLE game = spawn(L"\"" + std::wstring(self) + L"\" --idle");
    if (!game) {
        printf("FAIL: cannot start the stand-in game\n");
        return 1;
    }
    // As the launcher does: the ready event exists before the server starts,
    // and the carrier's init() runs only once it's set.
    HANDLE ready_event = CreateEventW(nullptr, TRUE, FALSE, poser_shm::kReadyEventName);
    HANDLE srv = spawn(L"\"" + server + L"\" --game-pid " + std::to_wstring(GetProcessId(game)) + L" --data \"" +
                       data + L"\"");
    if (!srv) {
        printf("FAIL: cannot start %ls\n", server.c_str());
        TerminateProcess(game, 0);
        return 1;
    }

    HANDLE waits[2] = {ready_event, srv};
    if (WaitForMultipleObjects(2, waits, FALSE, 30000) != WAIT_OBJECT_0) {
        printf("FAIL: the server never became ready (see mc2vr_poser.log next to it)\n");
        TerminateProcess(game, 0);
        return 1;
    }
    char eye_s[32];
    snprintf(eye_s, sizeof eye_s, "%.2f", eye);
    poser_link::set_eye_height(eye_s);
    poser_link::init();
    poser_link::RestSkeleton rest{};
    if (!poser_link::rest(rest)) {
        printf("FAIL: the link has no rest skeleton after the server's ready event\n");
        TerminateProcess(game, 0);
        return 1;
    }
    printf("server ready: rest eye height %.4f m, head joint %.4f m, parent[21]=%d\n", rest.eye_height,
           rest.head_height, rest.parent[21]);
    {
        // The grip -> wrist mapping as published: the file's matrices (row-major
        // 3x3 at 384, offsets at 456) as quaternions and offsets.
        std::vector<uint8_t> file;
        FILE *f = _wfopen((data + L"\\rest_joints.bin").c_str(), L"rb");
        if (f != nullptr) {
            uint8_t buf[480];
            if (fread(buf, 1, sizeof buf, f) == sizeof buf) file.assign(buf, buf + sizeof buf);
            fclose(f);
        }
        if (file.size() != 480) {
            printf("FAIL: cannot read rest_joints.bin (v2, 480 bytes)\n");
            TerminateProcess(game, 0);
            return 1;
        }
        double worst = 0;
        for (int h = 0; h < 2; h++) {
            float m[9], o[3];
            memcpy(m, file.data() + 384 + 36 * h, sizeof m);
            memcpy(o, file.data() + 456 + 12 * h, sizeof o);
            const math::Quat q = math::normalized(
                {rest.grip_to_wrist[h][0], rest.grip_to_wrist[h][1], rest.grip_to_wrist[h][2], rest.grip_to_wrist[h][3]});
            for (int c = 0; c < 3; c++) {
                const math::Vec3 axis = {c == 0 ? 1.0f : 0.0f, c == 1 ? 1.0f : 0.0f, c == 2 ? 1.0f : 0.0f};
                const math::Vec3 col = math::rotate(q, axis);
                worst = fmax(worst, fabs(col.x - m[c]) + fabs(col.y - m[3 + c]) + fabs(col.z - m[6 + c]));
            }
            for (int i = 0; i < 3; i++) worst = fmax(worst, fabs(rest.grip_offset[h][i] - o[i]));
        }
        printf("grip -> wrist mapping as published vs rest_joints.bin: max diff %.2e\n", worst);
        if (worst > 1e-5) {
            printf("FAIL: the published grip mapping differs from the file's\n");
            TerminateProcess(game, 0);
            return 1;
        }
    }

    // publish the stream, a little faster than real time
    const DWORD t0 = GetTickCount();
    uint32_t bodies = 0, last_seq = 0;
    for (const poser_shm::Sample &s : samples) {
        tracking::Sample t;
        t.time = s.time;
        t.grid = s.grid;
        t.flags = s.flags;
        for (int j = 0; j < 5; j++) {
            const poser_shm::Pose &p = s.pose[j];
            t.pose[j].pos = {p.pos[0], p.pos[1], p.pos[2]};
            t.pose[j].rot = {p.rot[0], p.rot[1], p.rot[2], p.rot[3]};
            t.pose[j].flags = p.flags;
        }
        poser_link::publish(t);
        poser_link::flush();
        poser_link::Body b;
        for (int i = 0; i < 500; i++) {
            if (poser_link::latest(b) && b.grid == s.grid) break;
            Sleep(1);
        }
        if (poser_link::latest(b) && b.seq != last_seq) bodies++, last_seq = b.seq;
    }
    poser_link::Body b{};
    bool got = false;
    for (int i = 0; i < 100; i++) {
        if (poser_link::latest(b) && b.grid == samples.back().grid) {
            got = true;
            break;
        }
        Sleep(20);
    }
    const double secs = (GetTickCount() - t0) / 1000.0;
    poser_link::report_window();  // baselines
    if (!got) {
        printf("FAIL: no body for the last sample (latest grid %lld, want %lld)\n", (long long)b.grid,
               (long long)samples.back().grid);
        TerminateProcess(game, 0);
        return 1;
    }

    // against the reference body for that sample
    uint32_t flags, frames;
    memcpy(&flags, last_case + 4, 4);
    memcpy(&frames, last_case + 8, 4);
    // the unfiltered body's pelvis, then the filtered body
    const float *raw = reinterpret_cast<const float *>(last_case + 16) + 80 * 60 + 6 + 126;
    const float *rf = raw + 22 * 21 + 6 + 126;
    const float *rglob = rf, *rloc = rf + 22 * 9, *rpos = rf + 22 * 18;
    double pos_err = 0, rot_err = 0, raw_pelvis_err = 0;
    {
        double g[9];
        quat_mat(b.raw_pelvis_rot, g);
        for (int e = 0; e < 9; e++) raw_pelvis_err = fmax(raw_pelvis_err, fabs(g[e] - raw[e]));
    }
    for (int j = 0; j < 22; j++) {
        double g[9], l[9];
        quat_mat(b.joint[j].global_rot, g);
        quat_mat(b.joint[j].local_rot, l);
        for (int e = 0; e < 9; e++) {
            rot_err = fmax(rot_err, fabs(g[e] - rglob[j * 9 + e]));
            rot_err = fmax(rot_err, fabs(l[e] - rloc[j * 9 + e]));
        }
        for (int e = 0; e < 3; e++) pos_err = fmax(pos_err, fabs(b.joint[j].pos[e] - rpos[j * 3 + e]));
    }
    printf("published %u samples in %.1f s; %u distinct bodies seen; last body seq %u grid %lld flags %u/%u frames "
           "%u/%u\n",
           n_samples, secs, bodies, b.seq, (long long)b.grid, b.flags, flags, b.window_frames, frames);
    printf("last body vs reference (filtered): rotation entries %.2e, positions %.2e m; unfiltered pelvis rotation "
           "%.2e\n", rot_err, pos_err, raw_pelvis_err);

    // the game exits -> the server exits
    TerminateProcess(game, 0);
    CloseHandle(game);
    const DWORD w = WaitForSingleObject(srv, 3000);
    printf("server exit after the game's: %s\n", w == WAIT_OBJECT_0 ? "yes" : "NO (still running)");
    if (w != WAIT_OBJECT_0) TerminateProcess(srv, 1);

    const bool ok = pos_err <= 1e-4 && rot_err <= 1e-4 && raw_pelvis_err <= 1e-4 && bodies == n_samples && b.flags == flags && b.window_frames == frames &&
                    w == WAIT_OBJECT_0;
    printf("%s\n", ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
