#include "debug/prof_waits.hpp"

#include <windows.h>

#include <cstdint>

#include "debug/prof.hpp"
#include "log.hpp"
#include "qpc.hpp"

namespace mc2vr::prof_waits {

namespace {

// Game IAT slots (.rdata; the game's code calls through these).
constexpr uintptr_t IAT_SLEEP = 0x00b0518c;
constexpr uintptr_t IAT_SLEEPEX = 0x00b0519c;
constexpr uintptr_t IAT_WFSO = 0x00b05090;

using Sleep_t = VOID(WINAPI *)(DWORD);
using SleepEx_t = DWORD(WINAPI *)(DWORD, BOOL);
using Wfso_t = DWORD(WINAPI *)(HANDLE, DWORD);
Sleep_t o_sleep = nullptr;
SleepEx_t o_sleepex = nullptr;
Wfso_t o_wfso = nullptr;
bool g_installed = false;

constexpr double kRunGapS = 50e-6;
constexpr double kMinWaitS = 20e-6;

// The calling thread's open Sleep(0) spin.
struct SpinRun {
    int64_t t0 = 0, t1 = 0;
    uintptr_t ret = 0;
    uint32_t calls = 0;
};
thread_local SpinRun t_run;

void flush_run()
{
    if (t_run.calls == 0) return;
    prof::slice("Sleep(0) spin", t_run.t0, t_run.t1, "caller", t_run.ret);
    t_run.calls = 0;
}

void trace_wait(const char *name, uintptr_t ret, int64_t t0, int64_t t1)
{
    flush_run();
    if ((double)(t1 - t0) >= kMinWaitS * (double)qpc::freq()) prof::slice(name, t0, t1, "caller", ret);
}

VOID WINAPI w_sleep(DWORD ms)
{
    const uintptr_t ret = (uintptr_t)__builtin_return_address(0);
    const int64_t t0 = qpc::now();
    o_sleep(ms);
    const int64_t t1 = qpc::now();
    if (ms != 0) {
        trace_wait("Sleep", ret, t0, t1);
        return;
    }
    if (t_run.calls != 0 && t_run.ret == ret && (double)(t0 - t_run.t1) < kRunGapS * (double)qpc::freq()) {
        t_run.t1 = t1;
        t_run.calls++;
        return;
    }
    flush_run();
    t_run = SpinRun{t0, t1, ret, 1};
}

DWORD WINAPI w_sleepex(DWORD ms, BOOL alertable)
{
    const uintptr_t ret = (uintptr_t)__builtin_return_address(0);
    const int64_t t0 = qpc::now();
    const DWORD r = o_sleepex(ms, alertable);
    trace_wait("SleepEx", ret, t0, qpc::now());
    return r;
}

DWORD WINAPI w_wfso(HANDLE h, DWORD ms)
{
    const uintptr_t ret = (uintptr_t)__builtin_return_address(0);
    const int64_t t0 = qpc::now();
    const DWORD r = o_wfso(h, ms);
    trace_wait("WaitForSingleObject", ret, t0, qpc::now());
    return r;
}

template <typename T>
void patch(uintptr_t slot, T wrapper, T *orig, const char *name)
{
    void **p = (void **)slot;
    DWORD old;
    if (!VirtualProtect(p, sizeof(void *), PAGE_READWRITE, &old)) {
        fatal("trace: VirtualProtect failed on %s slot %p (%lu)", name, (void *)slot, GetLastError());
    }
    *orig = (T)*p;
    if (*orig == nullptr) {
        fatal("trace: %s slot %p is empty", name, (void *)slot);
    }
    *p = (void *)wrapper;
    VirtualProtect(p, sizeof(void *), old, &old);
}

} // namespace

void install()
{
    if (!prof::enabled() || g_installed) return;
    patch(IAT_SLEEP, &w_sleep, &o_sleep, "Sleep");
    patch(IAT_SLEEPEX, &w_sleepex, &o_sleepex, "SleepEx");
    patch(IAT_WFSO, &w_wfso, &o_wfso, "WaitForSingleObject");
    g_installed = true;
    MC2VR_LOG("trace: wait wrappers on the game's Sleep / SleepEx / WaitForSingleObject imports");
}

void flush()
{
    if (g_installed) flush_run();
}

} // namespace mc2vr::prof_waits
