// mod_data — see mod_data.hpp.

#include "mod_data.hpp"

#include <windows.h>

#include <cstdio>
#include <cstring>
#include <cwchar>

#include "log.hpp"

namespace mc2vr::mod_data {

namespace {

constexpr const wchar_t *kWadRelative = L"data\\mc2vr.wad";

// The ANSI form of a wide path, or false if it isn't representable.
bool to_ansi(const wchar_t *path, char *out, size_t out_size)
{
    BOOL lossy = FALSE;
    int n = WideCharToMultiByte(CP_ACP, WC_NO_BEST_FIT_CHARS, path, -1, out, (int)out_size, nullptr, &lossy);
    return n > 0 && !lossy;
}

bool fits(const char *path, size_t max_len) { return strlen(path) < max_len; }

} // namespace

const wchar_t *carrier_dir()
{
    static wchar_t dir[MAX_PATH];
    if (dir[0] != L'\0') return dir;

    HMODULE self = nullptr;
    if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           (LPCWSTR)&carrier_dir, &self) == 0 ||
        self == nullptr) {
        fatal("mod_data: cannot locate own module (%lu)", GetLastError());
    }
    wchar_t path[MAX_PATH];
    DWORD n = GetModuleFileNameW(self, path, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) fatal("mod_data: GetModuleFileNameW failed (%lu)", GetLastError());
    wchar_t *slash = wcsrchr(path, L'\\');
    if (slash == nullptr) fatal("mod_data: the DLL path %ls has no directory", path);
    slash[1] = L'\0';
    wcscpy(dir, path);
    return dir;
}

bool wad_path(char *out, size_t out_size, size_t max_len)
{
    wchar_t full[MAX_PATH];
    if (swprintf(full, MAX_PATH, L"%ls%ls", carrier_dir(), kWadRelative) < 0) {
        snprintf(out, out_size, "<path too long>");
        return false;
    }

    // Relative to the current directory (the engine opens a path with a
    // separator as is): usually <GAME_DIR>, giving "mc2vr\data\mc2vr.wad".
    wchar_t cwd[MAX_PATH];
    DWORD cwd_len = GetCurrentDirectoryW(MAX_PATH, cwd);
    if (cwd_len > 0 && cwd_len < MAX_PATH - 1) {
        if (cwd[cwd_len - 1] != L'\\') {
            cwd[cwd_len++] = L'\\';
            cwd[cwd_len] = L'\0';
        }
        if (_wcsnicmp(full, cwd, cwd_len) == 0 && to_ansi(full + cwd_len, out, out_size) && fits(out, max_len)) {
            return true;
        }
    }
    if (to_ansi(full, out, out_size) && fits(out, max_len)) return true;

    // The short form exists only for an existing file.
    wchar_t short_path[MAX_PATH];
    DWORD n = GetShortPathNameW(full, short_path, MAX_PATH);
    if (n > 0 && n < MAX_PATH && to_ansi(short_path, out, out_size) && fits(out, max_len)) return true;

    char shown[MAX_PATH * 2];
    if (!to_ansi(full, shown, sizeof(shown))) snprintf(shown, sizeof(shown), "%ls", full);
    snprintf(out, out_size, "%s (no ANSI form under %u characters%s)", shown, (unsigned)max_len,
             n == 0 ? "; file not found" : "");
    return false;
}

} // namespace mc2vr::mod_data
