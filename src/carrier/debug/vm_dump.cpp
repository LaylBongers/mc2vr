// Live VM-chain reader — see vm_dump.hpp.

#include "vm_dump.hpp"

#include <windows.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <atomic>
#include <unordered_map>
#include <vector>

#include "debug/pe_image.hpp"
#include "hooks/frame_tick.hpp"
#include "log.hpp"

namespace mc2vr::vmdump {

namespace {

bool g_enabled = false;

constexpr uint32_t SLOT_THUNK = 0x024dc4ecu;  // [0x0046ab80] jmp target slot
constexpr uint32_t SLOT_HANDLER = 0x02299230u; // [0x01b950a0] jmp target slot
constexpr DWORD SECOND_READ_DELAY_MS = 15000;

void log_hex(uint32_t va, const uint8_t *b, uint32_t len)
{
    for (uint32_t i = 0; i < len; i += 32) {
        char line[32 * 3 + 1];
        char *p = line;
        for (uint32_t j = i; j < i + 32 && j < len; j++) p += sprintf(p, "%02X ", b[j]);
        MC2VR_LOG("vmdump:   %08X: %s", va + i, line);
    }
}

// pass 0/1 select the snapshot slot used for the pass-1 vs pass-0 comparison.
struct Snap {
    uint32_t va;
    std::vector<uint8_t> bytes;
};
std::vector<Snap> g_prev;

void dump_region(int pass, const char *label, uint32_t va, uint32_t len, std::vector<Snap> &cur)
{
    std::vector<uint8_t> rt(len), fi(len);
    if (!pe_image::read_runtime(va, rt.data(), len)) {
        MC2VR_LOG("vmdump: [%d] %s @%08X +%u: NOT READABLE at runtime", pass, label, va, len);
        return;
    }
    cur.push_back({va, rt});

    const bool have_file = pe_image::read_file(va, fi.data(), len);
    uint32_t diffs = 0;
    if (have_file) {
        for (uint32_t i = 0; i < len; i++) diffs += (rt[i] != fi[i]);
    }
    if (!have_file) {
        MC2VR_LOG("vmdump: [%d] %s @%08X +%u: no file image (outside PE sections)", pass, label, va, len);
    } else if (diffs == 0) {
        MC2VR_LOG("vmdump: [%d] %s @%08X +%u: runtime == file", pass, label, va, len);
    } else {
        MC2VR_LOG("vmdump: [%d] %s @%08X +%u: runtime DIFFERS from file in %u bytes", pass, label, va, len, diffs);
    }
    log_hex(va, rt.data(), len);
    if (have_file && diffs) {
        MC2VR_LOG("vmdump:   file image:");
        log_hex(va, fi.data(), len);
    }
    if (pass == 1) {
        for (const auto &p : g_prev) {
            if (p.va == va && p.bytes.size() == len) {
                uint32_t d = 0;
                for (uint32_t i = 0; i < len; i++) d += (rt[i] != p.bytes[i]);
                MC2VR_LOG("vmdump: [1] %s @%08X: %u bytes changed since first read", label, va, d);
            }
        }
    }
}

uint32_t read_u32(uint32_t va)
{
    uint32_t v = 0;
    pe_image::read_runtime(va, reinterpret_cast<uint8_t *>(&v), 4);
    return v;
}

void dump_chain(int pass)
{
    std::vector<Snap> cur;
    dump_region(pass, "thunk .text (jmp [slot])", 0x0046ab80u, 8, cur);
    dump_region(pass, "thunk slot", SLOT_THUNK, 4, cur);

    const uint32_t stub = read_u32(SLOT_THUNK);
    MC2VR_LOG("vmdump: [%d] thunk slot -> %08X (file image said 025628E0)", pass, stub);
    dump_region(pass, "stub (slot target)", stub, 64, cur);

    dump_region(pass, "Stext handler 01b950a0", 0x01b950a0u, 64, cur);
    dump_region(pass, "handler slot", SLOT_HANDLER, 4, cur);

    const uint32_t entry = read_u32(SLOT_HANDLER);
    MC2VR_LOG("vmdump: [%d] handler slot -> %08X (file image said 02AB0000)", pass, entry);
    dump_region(pass, "VM entry (handler slot target)", entry, 256, cur);

    if (pass == 0) g_prev = cur;
}


// ---- thunk-slot census ------------------------------------------------------------
// Every `jmp [slot]` in .text whose slot lies in the SecuROM range, with the
// target the FILE image names vs the target the slot holds NOW. A patched slot
// pointing back into .text means the "VM thunk" is native at runtime (found
// for 0x0046ab80, see docs/reverse_engineering/vm_thunk_patches.md).
// Slots are patched lazily, on first use (vm_thunk_patches.md): after the
// first census, report_window rescans every window, logs the newly patched
// count and rewrites the CSV, with the frame each slot was first seen patched.
std::unordered_map<uint32_t, uint64_t> g_first_patched;  // thunk -> frame (scan thread / poller, serialized)
std::atomic<bool> g_initial_done{false};

void scan_thunks()
{
    std::vector<pe_image::Thunk> thunks;
    if (!pe_image::scan_thunks(thunks)) {
        MC2VR_LOG("vmdump: thunk scan: .text not readable");
        return;
    }

    wchar_t path[MAX_PATH];
    HMODULE self = nullptr;
    FILE *csv = nullptr;
    if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                               GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           (LPCWSTR)&scan_thunks, &self) &&
        GetModuleFileNameW(self, path, MAX_PATH)) {
        wchar_t *slash = wcsrchr(path, L'\\');
        if (slash) {
            wcscpy(slash + 1, L"vm_thunks.csv");
            csv = _wfopen(path, L"w");
        }
    }
    if (csv) {
        fprintf(csv, "thunk,slot,file_target,runtime_target,file_region,runtime_region,patched,aligned16,"
                     "first_patched_frame\n");
    }
    const uint64_t frame = hooks::frame_count();
    uint32_t newly = 0;

    uint32_t total = 0, patched = 0, to_text = 0, unreadable = 0;
    uint32_t matrix[3][3] = {}; // [file region][runtime region]
    const char *const names[3] = {"text", "securom", "other"};
    auto idx = [](const char *r) { return r[0] == 't' ? 0 : r[0] == 's' ? 1 : 2; };

    for (const pe_image::Thunk &t : thunks) {
        total++;
        if (!t.have_runtime) { unreadable++; continue; }
        const bool pat = t.have_file && t.file_target != t.runtime_target;
        const char *fr = t.have_file ? pe_image::region_of(t.file_target) : "?";
        const char *rr = pe_image::region_of(t.runtime_target);
        uint64_t first = 0;
        if (pat) {
            patched++;
            auto [it, inserted] = g_first_patched.try_emplace(t.thunk, frame);
            if (inserted) newly++;
            first = it->second;
        }
        if (rr[0] == 't') to_text++;
        if (t.have_file) matrix[idx(fr)][idx(rr)]++;
        if (csv) {
            fprintf(csv, "%08X,%08X,%08X,%08X,%s,%s,%d,%d,%llu\n", t.thunk, t.slot, t.file_target,
                    t.runtime_target, fr, rr, pat ? 1 : 0, (t.thunk & 0xF) == 0 ? 1 : 0, (unsigned long long)first);
        }
    }
    if (csv) fclose(csv);

    MC2VR_LOG("vmdump: thunk scan frame %llu: %u thunks (jmp [slot in SecuROM range]); %u slots patched vs file "
              "(%u newly); %u resolve into .text now; %u slots unreadable; csv=%s",
              (unsigned long long)frame, total, patched, newly, to_text, unreadable,
              csv ? "vm_thunks.csv" : "(not written)");
    if (g_initial_done.load()) return;  // the region matrix once, at the first census
    for (int f = 0; f < 3; f++) {
        for (int r = 0; r < 3; r++) {
            if (matrix[f][r]) {
                MC2VR_LOG("vmdump:   file target %-7s -> runtime target %-7s : %u",
                          names[f], names[r], matrix[f][r]);
            }
        }
    }
}

DWORD WINAPI thread_main(void *)
{
    if (!pe_image::open()) {
        fatal("vmdump: cannot open/parse the exe image");
    }
    dump_chain(0);
    Sleep(SECOND_READ_DELAY_MS);
    dump_chain(1);
    scan_thunks();
    g_initial_done.store(true);
    MC2VR_LOG("vmdump: done");
    return 0;
}

} // namespace

bool set_enabled(const char *value)
{
    if (strcmp(value, "on") == 0) { g_enabled = true; return true; }
    if (strcmp(value, "off") == 0) { g_enabled = false; return true; }
    return false;
}

void report_window()
{
    if (!g_enabled || !g_initial_done.load()) return;
    scan_thunks();
}

void install()
{
    if (!g_enabled) return;
    HANDLE h = CreateThread(nullptr, 0, thread_main, nullptr, 0, nullptr);
    if (h == nullptr) fatal("vmdump: CreateThread failed (error %lu)", GetLastError());
    CloseHandle(h);
}

} // namespace mc2vr::vmdump
