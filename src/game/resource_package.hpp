// Resource packages (one per mounted .wad) and the frontend game state that
// mounts them. Source of truth: the Ghidra plates (ResourcePackage_PollLoad,
// ResourcePackage_Unmount, GameState2_Frontend_Update, Frontend_Mount*Wad);
// notes: docs/reverse_engineering/asset_pipeline.md#packages.
#pragma once

#include <cstddef>
#include <cstdint>

#include "game/function.hpp"
#include "game/global.hpp"

namespace mc2vr::game {

// ---- a package (vtable 0x00bea630, 0x5b4 bytes) ------------------------------------------
// Built in place (no heap ctor): vtable, memset(+0x404, 0, 0x48),
// Array_ConstructElements(+0x55c, 8, 4, FUN_005f9a70), ResourcePackage_Reset.
// The path is set by the owner; vtable +0x3c (ResourcePackage_PollLoad)
// then opens and reads it asynchronously and adds it to the package list.
struct ResourcePackage {
    void *vftable;           // +0x000 kResourcePackageVtable
    char path[0x400];        // +0x004 the .wad path (resolved by File_ResolvePath)
    uint8_t x404[0x454 - 0x404];
    uint8_t loaded;          // +0x454 poll finished: mounted, or missing
    uint8_t missing;         // +0x455 the file wasn't found (never added to the list)
    uint8_t resident;        // +0x456 survives the frontend's unmount (loading.wad, -patch)
    uint8_t x457[0x5b0 - 0x457];
    int32_t list_slot;       // +0x5b0 index in the package list, -1 = none
};
static_assert(offsetof(ResourcePackage, path) == 0x004 && offsetof(ResourcePackage, loaded) == 0x454 &&
              offsetof(ResourcePackage, missing) == 0x455 && offsetof(ResourcePackage, resident) == 0x456 &&
              offsetof(ResourcePackage, list_slot) == 0x5b0 && sizeof(ResourcePackage) == 0x5b4);

constexpr uintptr_t kResourcePackageVtable = 0x00bea630u;
constexpr uint32_t kResourcePackagePathMax = sizeof(ResourcePackage::path);
// File_Exists (the first step of the poll) copies a path containing a
// separator unbounded into a 120-byte stack buffer: a longer one overruns it.
constexpr uint32_t kFileExistsPathMax = 0x78;

// thiscall(package) -> AL: one step of the asynchronous open/read; true once
// mounted (in the list) or found missing.
inline constexpr Method<bool(ResourcePackage *)> ResourcePackage_PollLoad{
    "ResourcePackage_PollLoad", 0x3c, {ECX}};
// thiscall(package) -> AL (1): out of the list, buffers freed, file closed, reset.
inline constexpr Method<bool(ResourcePackage *)> ResourcePackage_Unmount{
    "ResourcePackage_Unmount", 0x38, {ECX}};
// ESI = package: clears the state (path, flags, buffers), slot -1.
inline constexpr Function<void(ResourcePackage *)> ResourcePackage_Reset{
    "ResourcePackage_Reset", 0x00874fa0u, {ESI}};
// stdcall(array, element size, count, element ctor (thiscall)), ret 0x10.
inline constexpr Function<void(void *, uint32_t, uint32_t, uintptr_t)> Array_ConstructElements{
    "Array_ConstructElements", 0x00401890u, {STK, STK, STK, STK}};
constexpr uintptr_t kPackageArrayElementCtor = 0x005f9a70u;  // zeroes 8 bytes at ECX

// ---- the frontend game state (g_GameState2_Frontend) -------------------------------------
// Owns the seven boot packages and mounts them in a step sequence (phase 1,
// step +0xc), unmounts the non-resident ones (phase 3). Frontend_ReloadPackages
// runs both synchronously on a world change (the main wad name switches
// between "shell" and the world's).
enum : uint32_t {
    kFrontendPhaseMount = 1,
    kFrontendPhaseMounted = 2,
    kFrontendPhaseUnmount = 3,
    kFrontendPhaseUnmounted = 4,
};
struct GameState2Frontend {
    void *vftable;                  // +0x0000 GameState2_vtable_Frontend 0x00bb0430
    uint32_t x004;
    uint32_t phase;                 // +0x0008 kFrontendPhase*
    int32_t step;                   // +0x000c the mount sequence's step (compared signed)
    ResourcePackage main;           // +0x0010 data\<main>.wad (missing: fatal)
    ResourcePackage mainPatch;      // +0x05c4 data\<main>-patch.wad
    ResourcePackage extra;          // +0x0b78 the wad at extraPath, if set
    ResourcePackage language;       // +0x112c data\<language>.wad
    ResourcePackage languagePatch;  // +0x16e0 data\<language>-patch.wad
    ResourcePackage loading;        // +0x1c94 data\loading.wad (resident)
    ResourcePackage loadingPatch;   // +0x2248 data\loading-patch.wad (resident)
    char mainName[0x40];            // +0x27fc "shell" at boot
    char extraPath[0x100];          // +0x283c
};
static_assert(offsetof(GameState2Frontend, phase) == 0x8 && offsetof(GameState2Frontend, step) == 0xc &&
              offsetof(GameState2Frontend, main) == 0x10 && offsetof(GameState2Frontend, mainPatch) == 0x5c4 &&
              offsetof(GameState2Frontend, extra) == 0xb78 && offsetof(GameState2Frontend, language) == 0x112c &&
              offsetof(GameState2Frontend, languagePatch) == 0x16e0 &&
              offsetof(GameState2Frontend, loading) == 0x1c94 &&
              offsetof(GameState2Frontend, loadingPatch) == 0x2248 &&
              offsetof(GameState2Frontend, mainName) == 0x27fc && offsetof(GameState2Frontend, extraPath) == 0x283c);

// thiscall(state, unused), ret 4: GameState2_vtable_Frontend +0xc.
inline constexpr Function<void(GameState2Frontend *, uint32_t)> GameState2_Frontend_Update{
    "GameState2_Frontend_Update", 0x004bfa80u, {ECX, STK}, Pops{4}};
// The mount steps, ESI = state; each advances state->step when its package is done.
inline constexpr Function<void(GameState2Frontend *)> Frontend_MountLoadingWad{
    "Frontend_MountLoadingWad", 0x004bff10u, {ESI}};
inline constexpr Function<void(GameState2Frontend *)> Frontend_MountLoadingPatchWad{
    "Frontend_MountLoadingPatchWad", 0x004bffd0u, {ESI}};
inline constexpr Function<void(GameState2Frontend *)> Frontend_MountMainWad{
    "Frontend_MountMainWad", 0x004bfc70u, {ESI}};
inline constexpr Function<void(GameState2Frontend *)> Frontend_MountMainPatchWad{
    "Frontend_MountMainPatchWad", 0x004bfd30u, {ESI}};
inline constexpr Function<void(GameState2Frontend *)> Frontend_MountExtraWad{
    "Frontend_MountExtraWad", 0x004bfc00u, {ESI}};
inline constexpr Function<void(GameState2Frontend *)> Frontend_MountLanguageWad{
    "Frontend_MountLanguageWad", 0x004bfdb0u, {ESI}};

// ---- globals ----------------------------------------------------------------------------
// The data directory the patch wads are formatted with (the same as g_BaseDir).
using g_PatchWadDir = GlobalArray<char, 0x00ed0f10u, 0x100>;
// [+0]: the current language's index into g_LanguageNames ("english", ...).
using g_LanguageSettings = Global<const uint32_t *, 0x01175018u>;
using g_LanguageNames = GlobalArray<const char *, 0x00cf181cu, 1>;

} // namespace mc2vr::game
