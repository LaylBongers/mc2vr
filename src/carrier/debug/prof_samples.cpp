#include "debug/prof_samples.hpp"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>

#include "debug/prof.hpp"
#include "log.hpp"
#include "qpc.hpp"

namespace mc2vr::prof_samples {

namespace {

constexpr int kMaxTargets = 8;
constexpr int kMaxFrames = 32;
constexpr int kStackWords = 512;  // the top 2 KB of a target's stack
constexpr uint32_t kRing = 1u << 15;  // samples (~16 s of two threads at 1 kHz)

struct Target {
    DWORD tid;
    HANDLE thread;
    uintptr_t stack_base;  // from its TEB: the copy never reads past it
};

struct RawSample {
    int64_t t;
    uint32_t tid;
    uint32_t n;
    uint32_t pc[kMaxFrames];
};

int g_hz = 0;  // 0: off
Target g_targets[kMaxTargets];
std::atomic<int> g_target_n{0};
SRWLOCK g_target_lock = SRWLOCK_INIT;  // registration only
RawSample *g_ring = nullptr;
std::atomic<uint32_t> g_head{0};
bool g_started = false;

// The game image (code bytes for the call checks; frames inside it are named).
uintptr_t g_image_lo = 0, g_image_hi = 0;

// Function table (data/mercenaries2_functions.tsv): starts sorted.
struct Sym {
    uint32_t start, end;
    uint32_t name;  // offset into g_names
};
std::vector<Sym> g_syms;
std::vector<char> g_names;

bool in_image(uintptr_t a) { return a >= g_image_lo && a < g_image_hi; }

void load_image_range()
{
    const uintptr_t base = (uintptr_t)GetModuleHandleW(nullptr);
    const auto *dos = (const IMAGE_DOS_HEADER *)base;
    const auto *nt = (const IMAGE_NT_HEADERS32 *)(base + dos->e_lfanew);
    g_image_lo = base;
    g_image_hi = base + nt->OptionalHeader.SizeOfImage;
}

void load_symbols()
{
    wchar_t path[MAX_PATH];
    HMODULE self = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            (LPCWSTR)&load_symbols, &self) ||
        !GetModuleFileNameW(self, path, MAX_PATH)) {
        return;
    }
    wchar_t *slash = wcsrchr(path, L'\\');
    if (slash == nullptr) return;
    wcscpy(slash + 1, L"data\\mercenaries2_functions.tsv");
    FILE *f = _wfopen(path, L"r");
    if (f == nullptr) {
        MC2VR_LOG("trace: samples: no data\\mercenaries2_functions.tsv next to the carrier: frames stay addresses");
        return;
    }
    char line[512];
    while (std::fgets(line, sizeof line, f)) {
        char *p = line;
        const uint32_t start = (uint32_t)std::strtoul(p, &p, 16);
        const uint32_t end = (uint32_t)std::strtoul(p, &p, 16);
        if (*p == '\t') p++;
        char *nl = std::strchr(p, '\n');
        if (nl != nullptr) *nl = '\0';
        g_syms.push_back(Sym{start, end, (uint32_t)g_names.size()});
        g_names.insert(g_names.end(), p, p + std::strlen(p) + 1);
    }
    std::fclose(f);
    MC2VR_LOG("trace: samples: %zu function names loaded", g_syms.size());
}

// The function containing pc: its index, or -1. Bodies Ghidra lists as huge
// (discontiguous, SecuROM-relocated chunks) count only up to the next start.
int find_sym(uint32_t pc)
{
    auto it = std::upper_bound(g_syms.begin(), g_syms.end(), pc,
                               [](uint32_t v, const Sym &s) { return v < s.start; });
    if (it == g_syms.begin()) return -1;
    --it;
    const bool contiguous = it->end - it->start < 0x10000;
    if (pc < it->end || (!contiguous)) return (int)(it - g_syms.begin());
    return -1;
}

uint32_t func_start(uint32_t pc)
{
    const int i = find_sym(pc);
    return i < 0 ? 0 : g_syms[i].start;
}

// Whether `ret` is the return address of a call into `callee` (0: unknown
// callee, any call form). Direct calls are checked against the callee (or a
// jmp thunk to it); indirect calls can't be.
bool is_call_return(uint32_t ret, uint32_t callee)
{
    if (!in_image(ret - 6) || !in_image(ret)) return false;
    const auto *b = (const uint8_t *)(uintptr_t)ret;
    if (b[-5] == 0xE8) {
        int32_t rel;
        std::memcpy(&rel, b - 4, 4);
        const uint32_t target = ret + (uint32_t)rel;
        if (callee == 0 || target == callee) return true;
        if (in_image(target) && in_image(target + 5) && *(const uint8_t *)(uintptr_t)target == 0xE9) {
            int32_t rel2;
            std::memcpy(&rel2, (const uint8_t *)(uintptr_t)target + 1, 4);
            return target + 5 + (uint32_t)rel2 == callee;
        }
        return false;
    }
    if (b[-6] == 0xFF && (b[-5] == 0x15 || (b[-5] >= 0x90 && b[-5] <= 0x97 && b[-5] != 0x94))) return true;
    if (b[-3] == 0xFF && b[-2] >= 0x50 && b[-2] <= 0x57 && b[-2] != 0x54) return true;
    if (b[-2] == 0xFF && ((b[-1] >= 0xD0 && b[-1] <= 0xD7) ||
                          (b[-1] >= 0x10 && b[-1] <= 0x17 && b[-1] != 0x14 && b[-1] != 0x15))) {
        return true;
    }
    return false;
}

void walk(uint32_t eip, const uint32_t *stack, int words, RawSample &s)
{
    s.n = 0;
    s.pc[s.n++] = eip;
    uint32_t callee = in_image(eip) ? func_start(eip) : 0;
    for (int i = 0; i < words && s.n < (uint32_t)kMaxFrames; i++) {
        const uint32_t w = stack[i];
        if (!in_image(w) || !is_call_return(w, callee)) continue;
        s.pc[s.n++] = w;
        callee = func_start(w);
    }
}

DWORD WINAPI sampler(void *)
{
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
    load_symbols();
    const int64_t period = qpc::freq() / g_hz;
    int64_t next = qpc::now();
    uint32_t stack[kStackWords];
    for (;;) {
        next += period;
        const int64_t wait = next - qpc::now();
        if (wait > 0) Sleep((DWORD)(wait * 1000 / qpc::freq()));
        const int n = g_target_n.load(std::memory_order_acquire);
        for (int k = 0; k < n; k++) {
            const Target &tg = g_targets[k];
            CONTEXT ctx{};
            ctx.ContextFlags = CONTEXT_CONTROL | CONTEXT_INTEGER;
            if (SuspendThread(tg.thread) == (DWORD)-1) continue;
            // Suspended: nothing here may take a lock (no allocation, no
            // VirtualQuery): the context and a bounded stack copy only.
            const bool ok = GetThreadContext(tg.thread, &ctx) != 0;
            int words = 0;
            if (ok && ctx.Esp != 0 && ctx.Esp < tg.stack_base) {
                words = (int)std::min<uintptr_t>((tg.stack_base - ctx.Esp) / 4, kStackWords);
                std::memcpy(stack, (const void *)(uintptr_t)ctx.Esp, (size_t)words * 4);
            }
            const int64_t t = qpc::now();
            ResumeThread(tg.thread);
            if (!ok) continue;
            const uint32_t h = g_head.load(std::memory_order_relaxed);
            RawSample &s = g_ring[h & (kRing - 1)];
            s.t = t;
            s.tid = tg.tid;
            walk(ctx.Eip, stack, words, s);
            g_head.store(h + 1, std::memory_order_release);
        }
    }
}

} // namespace

bool set_enabled(const char *value)
{
    if (std::strcmp(value, "off") == 0) {
        g_hz = 0;
    } else if (std::strcmp(value, "on") == 0) {
        g_hz = 1000;
    } else {
        const int hz = std::atoi(value);
        if (hz < 10 || hz > 4000) return false;
        g_hz = hz;
    }
    MC2VR_LOG("trace: debug_trace_samples=%s (%d Hz)", value, g_hz);
    return true;
}

bool enabled()
{
    return prof::enabled() && g_hz > 0;
}

void add_current_thread()
{
    static thread_local bool t_added = false;
    if (t_added || !enabled()) return;
    t_added = true;
    HANDLE h = nullptr;
    if (!DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &h,
                         THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, 0)) {
        MC2VR_LOG("trace: samples: DuplicateHandle failed (%lu)", GetLastError());
        return;
    }
    const auto *tib = (const NT_TIB *)NtCurrentTeb();
    AcquireSRWLockExclusive(&g_target_lock);
    const int n = g_target_n.load(std::memory_order_relaxed);
    if (n < kMaxTargets) {
        g_targets[n] = Target{GetCurrentThreadId(), h, (uintptr_t)tib->StackBase};
        g_target_n.store(n + 1, std::memory_order_release);
    }
    if (!g_started) {
        g_started = true;
        load_image_range();
        g_ring = new (std::nothrow) RawSample[kRing];
        if (g_ring == nullptr || CreateThread(nullptr, 0, sampler, nullptr, 0, nullptr) == nullptr) {
            MC2VR_LOG("trace: samples: sampler not started");
            g_target_n.store(0, std::memory_order_release);
        }
    }
    ReleaseSRWLockExclusive(&g_target_lock);
    MC2VR_LOG("trace: samples: thread %lu added (%d Hz)", GetCurrentThreadId(), g_hz);
}

void snapshot(int64_t t_min, std::vector<Sample> &out)
{
    if (g_ring == nullptr) return;
    const uint32_t h1 = g_head.load(std::memory_order_acquire);
    const uint32_t first = h1 > kRing ? h1 - kRing : 0;
    std::vector<RawSample> tmp(h1 - first);
    for (uint32_t k = first; k < h1; k++) tmp[k - first] = g_ring[k & (kRing - 1)];
    const uint32_t h2 = g_head.load(std::memory_order_acquire);
    const uint32_t valid = h2 > kRing ? h2 - kRing : 0;
    for (uint32_t k = std::max(first, valid); k < h1; k++) {
        const RawSample &r = tmp[k - first];
        if (r.t < t_min || r.n == 0 || r.n > (uint32_t)kMaxFrames) continue;
        out.push_back(Sample{r.t, r.tid, std::vector<uint32_t>(r.pc, r.pc + r.n)});
    }
}

std::string frame_name(uint32_t pc)
{
    char buf[96];
    if (in_image(pc)) {
        const int i = find_sym(pc);
        if (i >= 0) return &g_names[g_syms[i].name];
        std::snprintf(buf, sizeof buf, "0x%08x", pc);
        return buf;
    }
    HMODULE m = nullptr;
    char path[MAX_PATH];
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           (LPCSTR)(uintptr_t)pc, &m) &&
        GetModuleFileNameA(m, path, sizeof path)) {
        const char *base = std::strrchr(path, '\\');
        std::snprintf(buf, sizeof buf, "[%s]", base != nullptr ? base + 1 : path);
        return buf;
    }
    return "[unknown]";
}

} // namespace mc2vr::prof_samples
