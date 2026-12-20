// mc2vr launcher: start the game SUSPENDED, inject the carrier DLL, wait for
// the carrier's early hooks to be installed, then resume — hooks are live
// before the game executes anything. Orchestration only — all game memory
// *writes* happen in-process in the carrier.
//
// Layout: launcher + carrier are deployed into <game_dir>\mc2vr\. Paths are
// resolved relative to the launcher's own directory, so the working
// directory doesn't matter:
//   game exe   = <launcher_dir>\..\Mercenaries2.exe
//   carrier    = <launcher_dir>\mc2vr_carrier.dll
//   log file   = <launcher_dir>\mc2vr_launcher.log
//   poser      = <launcher_dir>\mc2vr_poser.exe (required, 64-bit; data in <launcher_dir>\data\)

#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdarg.h>

#include "inject.h"
#include "vr_registry.h"
#include "xr_runtime.h"
#include "common/poser_names.h"

#define GAME_EXE_DEFAULT     L"MERCENARIES2.EXE"
#define INJECT_TIMEOUT_MS   (30 * 1000)
/* The poser server loads 16.5 MB of weights and runs a self-test: well under this. */
#define POSER_READY_TIMEOUT_MS (30 * 1000)
#define ACK_TIMEOUT_MS      (15 * 1000)

static wchar_t g_launcher_dir[MAX_PATH];
static wchar_t g_log_path[MAX_PATH];
static FILE *g_log_file;

static void mc2_log(const char *fmt, ...)
{
    va_list ap;

    SYSTEMTIME st;
    GetLocalTime(&st);

    char line[1024];
    int n = snprintf(line, sizeof(line), "[%02u:%02u:%02u.%03u] ",
                     st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
    va_start(ap, fmt);
    vsnprintf(line + n, sizeof(line) - (size_t)n, fmt, ap);
    va_end(ap);

    fputs(line, stdout);
    fputc('\n', stdout);
    if (g_log_file) {
        fputs(line, g_log_file);
        fputc('\n', g_log_file);
        fflush(g_log_file);
    }
}

// Strip the final path component. Overwrites in place.
static void path_dirname(wchar_t *path)
{
    wchar_t *slash = wcsrchr(path, L'\\');
    if (slash) {
        *slash = L'\0';
    }
}

static void path_join(wchar_t *out, size_t out_elems, const wchar_t *dir, const wchar_t *name)
{
    _snwprintf(out, out_elems, L"%ls\\%ls", dir, name);
    out[out_elems - 1] = L'\0';
}

// Resolve `rel` (possibly relative) against `base` into a full path.
static BOOL resolve_path(const wchar_t *rel, const wchar_t *base, wchar_t *out, size_t out_elems)
{
    wchar_t tmp[MAX_PATH];
    if (GetFullPathNameW(rel, MAX_PATH, tmp, NULL) == 0) {
        return FALSE;
    }
    (void)base;
    wcscpy_s(out, out_elems, tmp);
    return TRUE;
}

static BOOL file_exists(const wchar_t *path)
{
    return GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES;
}

// The poser server (docs/poser_server.md): a 64-bit process next to the
// launcher, started in this prefix (so its named shared memory is the
// carrier's) while the game is still suspended. It watches the game's PID and
// exits with it. Required: returns 0 once the server reports ready, nonzero
// (logged) if it's missing, fails to start, exits, or doesn't get ready.
static int start_poser(DWORD game_pid)
{
    wchar_t exe[MAX_PATH];
    path_join(exe, MAX_PATH, g_launcher_dir, L"mc2vr_poser.exe");
    if (!file_exists(exe)) {
        mc2_log("fatal: poser server %ls not found (./launch.sh builds and deploys it)", exe);
        return 1;
    }
    /* Created before the server, so its SetEvent can't be missed. */
    HANDLE ready = CreateEventW(NULL, TRUE, FALSE, MC2VR_POSER_READY_EVENT_NAME);
    if (!ready) {
        mc2_log("fatal: poser ready event creation failed (%lu)", GetLastError());
        return 1;
    }
    wchar_t cmd[MAX_PATH + 64];
    _snwprintf(cmd, MAX_PATH + 64, L"\"%ls\" --game-pid %lu", exe, game_pid);
    cmd[MAX_PATH + 63] = L'\0';
    STARTUPINFOW si;
    ZeroMemory(&si, sizeof(si));
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi;
    ZeroMemory(&pi, sizeof(pi));
    if (!CreateProcessW(exe, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, g_launcher_dir, &si, &pi)) {
        mc2_log("fatal: poser server CreateProcessW failed (%lu)", GetLastError());
        CloseHandle(ready);
        return 1;
    }
    CloseHandle(pi.hThread);
    mc2_log("poser server started (pid=%lu), log: mc2vr_poser.log; waiting for ready", pi.dwProcessId);
    HANDLE waits[2] = {ready, pi.hProcess};
    const DWORD w = WaitForMultipleObjects(2, waits, FALSE, POSER_READY_TIMEOUT_MS);
    int rc = 0;
    if (w == WAIT_OBJECT_0) {
        mc2_log("poser server ready");
    } else if (w == WAIT_OBJECT_0 + 1) {
        DWORD code = 0;
        GetExitCodeProcess(pi.hProcess, &code);
        mc2_log("fatal: the poser server exited (code %lu) before getting ready; see mc2vr_poser.log", code);
        rc = 1;
    } else {
        mc2_log("fatal: the poser server didn't get ready within %u ms; see mc2vr_poser.log",
                (unsigned)POSER_READY_TIMEOUT_MS);
        TerminateProcess(pi.hProcess, 1);
        rc = 1;
    }
    CloseHandle(pi.hProcess);
    CloseHandle(ready);
    return rc;
}

// Scan the log once for a line containing `needle`.
// DXVK's configuration for the game (docs/launcher.md): d3d9.useD32forD24
// maps every 24-bit depth format to a float one (D24S8 ->
// VK_FORMAT_D32_SFLOAT_S8_UINT) on every GPU, not only where D24 is
// unsupported; reversed-Z needs it (docs/depth_precision.md; the carrier
// checks the format and stops otherwise). DXVK reads DXVK_CONFIG (options
// separated by ';', applied over any dxvk.conf) from the environment when the
// game creates its D3D9 object; the game inherits ours. A value already set
// is kept, ours appended.
#define DXVK_OPTIONS L"d3d9.useD32forD24 = True"

static int dxvk_config_init(void)
{
    wchar_t value[2048];
    const DWORD n = GetEnvironmentVariableW(L"DXVK_CONFIG", value, (DWORD)(sizeof(value) / sizeof(value[0])));
    if (n >= sizeof(value) / sizeof(value[0])) {
        mc2_log("fatal: DXVK_CONFIG is longer than %u characters", (unsigned)(sizeof(value) / sizeof(value[0])));
        return 1;
    }
    if (n == 0) {
        wcscpy_s(value, sizeof(value) / sizeof(value[0]), DXVK_OPTIONS);
    } else if (wcslen(value) + 1 + wcslen(DXVK_OPTIONS) < sizeof(value) / sizeof(value[0])) {
        wcscat_s(value, sizeof(value) / sizeof(value[0]), L";");
        wcscat_s(value, sizeof(value) / sizeof(value[0]), DXVK_OPTIONS);
    } else {
        mc2_log("fatal: DXVK_CONFIG has no room for %ls", DXVK_OPTIONS);
        return 1;
    }
    if (!SetEnvironmentVariableW(L"DXVK_CONFIG", value)) {
        mc2_log("fatal: setting DXVK_CONFIG failed (%lu)", GetLastError());
        return 1;
    }
    mc2_log("DXVK_CONFIG=%ls", value);
    return 0;
}

static BOOL log_has_line(const wchar_t *path, const char *needle)
{
    FILE *f = _wfopen(path, L"r");
    if (!f) {
        return FALSE;
    }
    char line[512];
    BOOL found = FALSE;
    while (fgets(line, sizeof(line), f)) {
        if (strstr(line, needle) != NULL) {
            found = TRUE;
            break;
        }
    }
    fclose(f);
    return found;
}

// Poll the log for a line containing `needle`. Stops early when `process`
// (if given) exits: the carrier's fatal() terminates the game.
static BOOL wait_for_log_line(const wchar_t *path, const char *needle, DWORD timeout_ms, HANDLE process)
{
    for (DWORD waited = 0; waited < timeout_ms; waited += 50) {
        if (log_has_line(path, needle)) {
            return TRUE;
        }
        if (process != NULL && WaitForSingleObject(process, 0) == WAIT_OBJECT_0) {
            return log_has_line(path, needle);
        }
        Sleep(50);
    }
    return log_has_line(path, needle); // final scan at the deadline
}

int main(void) // no arguments: everything is resolved from the install layout
{
    // ---- Locate ourselves ------------------------------------------------
    if (GetModuleFileNameW(NULL, g_launcher_dir, MAX_PATH) == 0) {
        fprintf(stderr, "fatal: cannot determine launcher path\n");
        return 1;
    }
    path_dirname(g_launcher_dir);
    path_join(g_log_path, MAX_PATH, g_launcher_dir, L"mc2vr_launcher.log");

    g_log_file = _wfopen(g_log_path, L"w");
    if (!g_log_file) {
        fwprintf(stderr, L"fatal: cannot write the launcher log %ls (is the deploy dir writable?)\n", g_log_path);
        return 1;
    }

    mc2_log("mc2vr launcher starting (pid=%lu)", GetCurrentProcessId());

    // ---- Resolve paths ----------------------------------------------------
    wchar_t game_dir[MAX_PATH];
    wcscpy_s(game_dir, MAX_PATH, g_launcher_dir);
    path_dirname(game_dir); // launcher lives in <game_dir>\mc2vr

    wchar_t game_exe[MAX_PATH];
    wchar_t carrier_dll[MAX_PATH];
    path_join(game_exe, MAX_PATH, game_dir, GAME_EXE_DEFAULT);
    path_join(carrier_dll, MAX_PATH, g_launcher_dir, L"mc2vr_carrier.dll");

    if (!file_exists(game_exe)) {
        mc2_log("fatal: game exe not found: %ls", game_exe);
        return 1;
    }
    if (!file_exists(carrier_dll)) {
        mc2_log("fatal: carrier dll not found: %ls", carrier_dll);
        return 1;
    }
    mc2_log("game exe : %ls", game_exe);
    mc2_log("carrier  : %ls", carrier_dll);

    // ---- VR environment -------------------------------------------------
    // Whether a 32-bit process finds a 32-bit OpenXR runtime (xr_runtime.h):
    // the registry init below and the game's OpenXR session both need one.
    // Then the Wine VR registry the game's DXVK reads at device creation,
    // published before the game starts (vr_registry.h).
    {
        char fix[1400];
        const char *why = "";
        if (xr_runtime_32_check(fix, sizeof(fix), &why)) {
            mc2_log("32-bit OpenXR runtime: ok (%s)", why);
        } else if (fix[0] != '\0') {
            mc2_log("fatal: 32-bit OpenXR runtime: %s — the Wine VR registry init and in-process "
                    "OpenXR won't find a runtime. Register SteamVR's 32-bit one (once): %s", why, fix);
            return 1;
        } else {
            mc2_log("fatal: 32-bit OpenXR runtime: %s — the Wine VR registry init and in-process "
                    "OpenXR won't find a runtime", why);
            return 1;
        }
    }
    vr_registry_init(mc2_log);
    if (dxvk_config_init() != 0) {
        return 1;
    }

    // ---- Start the game ----------------------------------------------------
    STARTUPINFOW si;
    ZeroMemory(&si, sizeof(si));
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi;
    ZeroMemory(&pi, sizeof(pi));

    // Drop the previous run's carrier log so the markers polled below can
    // only come from this run.
    wchar_t carrier_log[MAX_PATH];
    path_join(carrier_log, MAX_PATH, g_launcher_dir, L"mc2vr_carrier.log");
    DeleteFileW(carrier_log);

    if (!CreateProcessW(game_exe, NULL, NULL, NULL, FALSE, CREATE_SUSPENDED,
                        NULL, game_dir, &si, &pi)) {
        mc2_log("fatal: CreateProcessW failed (%lu)", GetLastError());
        return 1;
    }
    mc2_log("game started suspended (pid=%lu)", pi.dwProcessId);

    // ---- The poser server, before the game runs ------------------------------
    if (start_poser(pi.dwProcessId) != 0) {
        TerminateProcess(pi.hProcess, 1);
        CloseHandle(pi.hProcess);
        return 1;
    }

    // No module-base check here: a suspended process has no module list yet.
    // The carrier verifies base + build lock in-process before hooking.
    DWORD rc;

    // ---- Inject the carrier --------------------------------------------------
    rc = mc2_inject_dll(pi.hProcess, carrier_dll, INJECT_TIMEOUT_MS);
    if (rc != 0) {
        mc2_log("fatal: carrier injection failed (rc=%lu)", rc);
        TerminateProcess(pi.hProcess, 1);
        CloseHandle(pi.hProcess);
        return 1;
    }
    mc2_log("carrier injected");

    // ---- Wait for the carrier's early hooks, then resume ---------------------
    // The marker is logged at the end of carrier attach. A carrier FATAL
    // (build lock, hook install, ...) terminates the game instead. Poll for
    // the actual line, not bare file existence — the file exists before its
    // first line.
    BOOL acked = wait_for_log_line(carrier_log, "early init done", ACK_TIMEOUT_MS, pi.hProcess);
    if (!acked) {
        if (WaitForSingleObject(pi.hProcess, 0) == WAIT_OBJECT_0) {
            mc2_log("fatal: the game exited during carrier attach — see the FATAL line in %ls", carrier_log);
        } else {
            mc2_log("fatal: carrier never reported early init — not resuming the game");
        }
        TerminateProcess(pi.hProcess, 1);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        return 1;
    }
    if (ResumeThread(pi.hThread) == (DWORD)-1) {
        mc2_log("fatal: ResumeThread failed (%lu)", GetLastError());
        TerminateProcess(pi.hProcess, 1);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        return 1;
    }
    mc2_log("early hooks in place — game resumed");
    CloseHandle(pi.hThread);
    // Game keeps running on its own from here.
    CloseHandle(pi.hProcess);

    // Wait for the carrier's post-boot installs ("init complete", logged at the
    // game's first Present) so the dump below is informative.
    wait_for_log_line(carrier_log, "init complete", 10000, NULL);

    FILE *f = _wfopen(carrier_log, L"r");
    if (f) {
        // Rewind and dump everything written so far.
        fseek(f, 0, SEEK_SET);
        mc2_log("---- carrier log ----");
        char line[512];
        while (fgets(line, sizeof(line), f)) {
            fputs(line, stdout);
            if (g_log_file) {
                fputs(line, g_log_file);
            }
        }
        fclose(f);
        mc2_log("---- end carrier log ----");
    } else {
        mc2_log("warning: carrier ack not found after %us — check mc2vr_carrier.log",
                ACK_TIMEOUT_MS / 1000);
    }

    mc2_log("done — game is running with the carrier attached");
    if (g_log_file) {
        fclose(g_log_file);
    }
    return 0;
}
