// Where the mod's own files live: the carrier's deploy directory
// (<GAME_DIR>/mc2vr/, next to mc2vr.dll and mc2vr.conf; launch.sh deploys
// it) and its data/ folder, which holds the mod's package (mc2vr.wad). The
// engine-side mount is reimpl/resources/frontend_packages.cpp
// (docs/reverse_engineering/asset_pipeline.md#the-mod-package).
#pragma once

#include <cstddef>

namespace mc2vr::mod_data {

// The carrier DLL's directory, with a trailing backslash. Fatal if the
// module can't be located (nothing of the mod works without it).
const wchar_t *carrier_dir();

// The mod package's path in the form the engine's file layer takes
// (ANSI; a path with a separator is used as is, relative to the current
// directory): relative to the current directory when the carrier dir is
// under it, else absolute, else its short (8.3) form. Must stay below
// `max_len` characters (the engine's existence check copies it into a
// 120-byte buffer). Writes it to `out` and returns true; false (and a reason
// in `out`) when no such form exists — then the package can't be mounted.
bool wad_path(char *out, size_t out_size, size_t max_len);

} // namespace mc2vr::mod_data
