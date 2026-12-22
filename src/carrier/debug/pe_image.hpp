// The exe's on-disk image next to its runtime memory, for the debug tools that
// compare the two (vm_dump, weapon_census): the file bytes of a VA, a guarded
// read of live memory, and the jmp [slot] thunk census over .text.
#pragma once

#include <cstdint>
#include <vector>

namespace mc2vr::pe_image {

inline constexpr uint32_t kTextLo = 0x00401000u, kTextHi = 0x00b04fffu;
inline constexpr uint32_t kSecuromLo = 0x01a48000u, kSecuromHi = 0x03771f0fu;

// Opens and parses the exe once (idempotent, thread-safe). False on failure.
bool open();

// The file image of [va, va+len): bytes past a section's raw data read as
// zero (as the loader maps them). False if va is outside every section or
// open() failed.
bool read_file(uint32_t va, void *out, uint32_t len);

// Live memory, page-checked (committed, no guard / no-access). False if any
// part is unreadable.
bool read_runtime(uint32_t va, void *out, uint32_t len);

// "text", "securom" or "other".
const char *region_of(uint32_t va);

// Every `jmp [slot]` (FF 25 <slot32>) in .text whose slot lies in the SecuROM
// range, with the slot's file and runtime values.
struct Thunk {
    uint32_t thunk, slot, file_target, runtime_target;
    bool have_file, have_runtime;
};
// False if .text is unreadable.
bool scan_thunks(std::vector<Thunk> &out);

} // namespace mc2vr::pe_image
