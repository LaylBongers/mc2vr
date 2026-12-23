// GameState2_Frontend_Update — see frontend_packages.hpp.

#include "reimpl/resources/frontend_packages.hpp"

#include <cstdio>
#include <cstring>

#include "game/resource_package.hpp"
#include "log.hpp"
#include "mod_data.hpp"

namespace mc2vr::reimpl {

using game::GameState2Frontend;
using game::ResourcePackage;

namespace {

// The mod package, built in place on first use the way the frontend's static
// init builds its own (the game's code isn't callable at carrier load).
alignas(16) ResourcePackage g_mod_package;
bool g_mod_package_built = false;

void build_mod_package()
{
    if (g_mod_package_built) return;
    ResourcePackage *p = &g_mod_package;
    memset(p, 0, sizeof(*p));
    p->vftable = reinterpret_cast<void *>(game::kResourcePackageVtable);
    memset(reinterpret_cast<uint8_t *>(p) + 0x404, 0, 0x48);
    game::Array_ConstructElements(reinterpret_cast<uint8_t *>(p) + 0x55c, 8, 4, game::kPackageArrayElementCtor);
    game::ResourcePackage_Reset(p);
    g_mod_package_built = true;
}

// Unmount a package the way phase 3 does: only one that finished polling
// and isn't resident.
void unmount_if_loaded(ResourcePackage *p)
{
    if (p->loaded && !p->resident) game::ResourcePackage_Unmount(p);
}

// Frontend_MountLanguagePatchWad (0x004bfe80), steps 12-13: "<patch dir>\
// <language>-patch.wad" into the language-patch package; a missing file is
// tolerated.
void Frontend_MountLanguagePatchWad(GameState2Frontend *state)
{
    if (state->step < 13) {
        char path[0x100];
        const char *language = game::g_LanguageNames::data()[*game::g_LanguageSettings::get()];
        snprintf(path, sizeof(path), "%s\\%s-patch.wad", game::g_PatchWadDir::data(), language);
        strcpy(state->languagePatch.path, path);
        state->step = 13;
    }
    if (game::ResourcePackage_PollLoad(&state->languagePatch) || state->languagePatch.missing) {
        // Original: step 14 and phase 2 (mounted). Ours continues with the
        // mod package.
        state->step = 14;
    }
}

// Mod, steps 14-15: the mod package, after every package of the game's, so
// it's the newest in the list and searched first. Missing is tolerated.
void Frontend_MountModWad(GameState2Frontend *state)
{
    if (state->step < 15) {
        build_mod_package();
        char path[game::kResourcePackagePathMax];
        if (!mod_data::wad_path(path, sizeof(path), game::kFileExistsPathMax)) {
            MC2VR_LOG("mod package: not mounted: %s", path);
            state->step = 16;
            state->phase = game::kFrontendPhaseMounted;
            return;
        }
        strcpy(g_mod_package.path, path);
        state->step = 15;
    }
    if (game::ResourcePackage_PollLoad(&g_mod_package) || g_mod_package.missing) {
        if (g_mod_package.missing) {
            MC2VR_LOG("mod package: %s missing (not mounted)", g_mod_package.path);
        } else {
            MC2VR_LOG("mod package: mounted %s (package slot %d)", g_mod_package.path, g_mod_package.list_slot);
        }
        state->step = 16;
        state->phase = game::kFrontendPhaseMounted;
    }
}

// Mod: the mod package's release, first in phase 3 (the newest package).
void release_mod_package()
{
    ResourcePackage *p = &g_mod_package;
    if (!g_mod_package_built || !p->loaded || p->resident) return;
    if (p->missing) {
        // Never got a list slot: ResourcePackage_Unmount would index the
        // list with -1. Its reset is all a missing package needs.
        game::ResourcePackage_Reset(p);
        return;
    }
    char path[game::kResourcePackagePathMax];
    strcpy(path, p->path);
    game::ResourcePackage_Unmount(p);
    MC2VR_LOG("mod package: released %s", path);
}

} // namespace

void GameState2_Frontend_Update(GameState2Frontend *state, uint32_t /*unused*/)
{
    if (state->phase == game::kFrontendPhaseMount) {
        int32_t step = state->step;
        if (step < 2) {
            game::Frontend_MountLoadingWad(state);
        } else if (step < 4) {
            game::Frontend_MountLoadingPatchWad(state);
        } else if (step < 6) {
            game::Frontend_MountMainWad(state);
        } else if (step < 8) {
            game::Frontend_MountMainPatchWad(state);
        } else if (step < 10) {
            game::Frontend_MountExtraWad(state);
        } else if (step < 12) {
            game::Frontend_MountLanguageWad(state);
        } else if (step < 14) {
            Frontend_MountLanguagePatchWad(state);
        } else {
            Frontend_MountModWad(state);  // mod
        }
    } else if (state->phase == game::kFrontendPhaseUnmount) {
        state->step = 0;
        release_mod_package();  // mod
        unmount_if_loaded(&state->languagePatch);
        unmount_if_loaded(&state->language);
        unmount_if_loaded(&state->extra);
        unmount_if_loaded(&state->mainPatch);
        unmount_if_loaded(&state->main);
        unmount_if_loaded(&state->loadingPatch);
        unmount_if_loaded(&state->loading);
        state->phase = game::kFrontendPhaseUnmounted;
    }
}

} // namespace mc2vr::reimpl
