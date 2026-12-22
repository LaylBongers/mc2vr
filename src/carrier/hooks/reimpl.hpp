// Reimplemented functions (src/carrier/reimpl/) replacing their originals.
//
// Each one is an inline hook on the original's entry, jumping to an entry
// stub that adapts the original's convention to ours (hooks/entry.hpp). The
// table also gives each original's code range: hooks/site.hpp refuses other
// hooks inside a replaced original.
//
// An original whose entry can't be hooked (a SecuROM `jmp [slot]` thunk to
// relocated code) is replaced at its plaintext call sites instead: each
// `call rel32` to the thunk is redirected to the same kind of entry. The
// call instructions count as replaced code for the guard.
#pragma once

#include <cstdint>

namespace mc2vr::hooks {

namespace entry_abi {
struct EntryInfo;
}

struct Replacement {
    const char *name;                    // Ghidra name of the original
    uintptr_t lo, hi;                    // the original's code, [lo, hi)
    const entry_abi::EntryInfo *entry;   // ours, behind the original's convention (hooks/entry.hpp)
};

// The replaced original whose code contains va, or nullptr.
const Replacement *replaced_at(uintptr_t va);

// Installs every replacement.
void install_reimpl();

} // namespace mc2vr::hooks
