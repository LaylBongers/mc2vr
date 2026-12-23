// GameState2_Frontend_Update (0x004bfa80) — reimplementation, with
// Frontend_MountLanguagePatchWad (0x004bfe80, its only caller is the
// original) transcribed in it.
//
// STATUS: transcribed (2026-12-24) from the disassembly; not live-verified yet.
// Ghidra plates: GameState2_Frontend_Update, Frontend_MountLanguagePatchWad,
// ResourcePackage_PollLoad / _Unmount. Notes:
// docs/reverse_engineering/asset_pipeline.md#packages.
// Original: thiscall(state, unused), ret 4 (GameState2_vtable_Frontend +0xc).
// Entry: game::GameState2_Frontend_Update (hooks/reimpl.cpp).
//
// The owner of the boot packages: phase 1 runs the mount steps (loading,
// loading-patch, main, main-patch, extra, language, language-patch; each
// step sets a package's path, then polls it until mounted or missing),
// phase 3 unmounts every non-resident package. Frontend_ReloadPackages runs
// both on a world change, so the main wad ("shell" or the world's) and its
// patch are swapped there.
//
// Mod: one more step after the language patch (steps 14-15): the mod
// package, <carrier dir>\data\mc2vr.wad (mod_data::wad_path), a package of
// our own built like the frontend's, mounted with the same calls and
// tolerated missing like a patch wad. Mounted last, it's the newest in the
// package list, so ResourcePackages_GetAssetState searches it first. Phase 3
// releases it first (the reverse of the mount order, like the original).
//
// Deviations: the language-patch step ends at step 14 instead of setting
// phase 2 (the mod step does, at step 16); the language-patch path is
// formatted with snprintf; a missing mod package is reset instead of
// unmounted (ResourcePackage_Unmount indexes the list with slot -1 for a
// package that never got a slot).
//
// Calls (original): Frontend_MountLoadingWad, Frontend_MountLoadingPatchWad,
// Frontend_MountMainWad, Frontend_MountMainPatchWad, Frontend_MountExtraWad,
// Frontend_MountLanguageWad, ResourcePackage_PollLoad (vtable +0x3c),
// ResourcePackage_Unmount (+0x38). Mod: Array_ConstructElements,
// ResourcePackage_Reset (the package's construction).
// Writes: state->phase, state->step, the packages' paths.
#pragma once

#include <cstdint>

namespace mc2vr::game {
struct GameState2Frontend;
}

namespace mc2vr::reimpl {

void GameState2_Frontend_Update(game::GameState2Frontend *state, uint32_t unused);

} // namespace mc2vr::reimpl
