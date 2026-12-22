// On-disk image vs runtime memory — see pe_image.hpp.

#include "debug/pe_image.hpp"

#include <windows.h>

#include <cstdio>
#include <cstring>

namespace mc2vr::pe_image {

namespace {

struct Section {
    uint32_t va, vsize, raw_off, raw_size;
};
std::vector<Section> g_sections;
FILE *g_exe = nullptr;
bool g_open_ok = false;
INIT_ONCE g_once = INIT_ONCE_STATIC_INIT;
SRWLOCK g_file_lock = SRWLOCK_INIT;

BOOL CALLBACK open_once(PINIT_ONCE, PVOID, PVOID *)
{
    wchar_t path[MAX_PATH];
    if (GetModuleFileNameW(nullptr, path, MAX_PATH) == 0) return TRUE;
    g_exe = _wfopen(path, L"rb");
    if (!g_exe) return TRUE;

    uint8_t hdr[4096];
    if (fread(hdr, 1, sizeof(hdr), g_exe) != sizeof(hdr)) return TRUE;
    auto *dos = reinterpret_cast<IMAGE_DOS_HEADER *>(hdr);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return TRUE;
    auto *nt = reinterpret_cast<IMAGE_NT_HEADERS32 *>(hdr + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return TRUE;
    const uint32_t base = nt->OptionalHeader.ImageBase;
    auto *sec = IMAGE_FIRST_SECTION(nt);
    for (unsigned i = 0; i < nt->FileHeader.NumberOfSections; i++) {
        g_sections.push_back({base + sec[i].VirtualAddress, sec[i].Misc.VirtualSize, sec[i].PointerToRawData,
                              sec[i].SizeOfRawData});
    }
    g_open_ok = true;
    return TRUE;
}

} // namespace

bool open()
{
    InitOnceExecuteOnce(&g_once, open_once, nullptr, nullptr);
    return g_open_ok;
}

bool read_file(uint32_t va, void *out_v, uint32_t len)
{
    if (!open()) return false;
    auto *out = static_cast<uint8_t *>(out_v);
    for (const auto &s : g_sections) {
        if (va < s.va || va + len > s.va + (s.vsize > s.raw_size ? s.vsize : s.raw_size)) continue;
        memset(out, 0, len);
        const uint32_t rel = va - s.va;
        if (rel < s.raw_size) {
            const uint32_t n = (rel + len <= s.raw_size) ? len : s.raw_size - rel;
            AcquireSRWLockExclusive(&g_file_lock);
            const bool ok = fseek(g_exe, (long)(s.raw_off + rel), SEEK_SET) == 0 && fread(out, 1, n, g_exe) == n;
            ReleaseSRWLockExclusive(&g_file_lock);
            if (!ok) return false;
        }
        return true;
    }
    return false;
}

bool read_runtime(uint32_t va, void *out_v, uint32_t len)
{
    auto *out = static_cast<uint8_t *>(out_v);
    uint32_t done = 0;
    while (done < len) {
        MEMORY_BASIC_INFORMATION mbi;
        if (VirtualQuery((void *)(uintptr_t)(va + done), &mbi, sizeof(mbi)) == 0) return false;
        if (mbi.State != MEM_COMMIT || (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD))) return false;
        const uintptr_t end = (uintptr_t)mbi.BaseAddress + mbi.RegionSize;
        uint32_t n = (uint32_t)(end - (va + done));
        if (n > len - done) n = len - done;
        memcpy(out + done, (void *)(uintptr_t)(va + done), n);
        done += n;
    }
    return true;
}

const char *region_of(uint32_t a)
{
    if (a >= kTextLo && a <= kTextHi) return "text";
    if (a >= kSecuromLo && a <= kSecuromHi) return "securom";
    return "other";
}

bool scan_thunks(std::vector<Thunk> &out)
{
    out.clear();
    const uint32_t len = kTextHi - kTextLo + 1;
    std::vector<uint8_t> text(len);
    if (!read_runtime(kTextLo, text.data(), len)) return false;
    for (uint32_t i = 0; i + 6 <= len; i++) {
        if (text[i] != 0xFF || text[i + 1] != 0x25) continue;
        uint32_t slot;
        memcpy(&slot, &text[i + 2], 4);
        if (slot < kSecuromLo || slot > kSecuromHi) continue;
        Thunk t{};
        t.thunk = kTextLo + i;
        t.slot = slot;
        t.have_file = read_file(slot, &t.file_target, 4);
        t.have_runtime = read_runtime(slot, &t.runtime_target, 4);
        out.push_back(t);
    }
    return true;
}

} // namespace mc2vr::pe_image
