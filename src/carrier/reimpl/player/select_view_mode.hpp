// Player_SelectViewMode (0x006a1c70..0x006a1e55) — reimplementation.
//
// STATUS: transcribed from disassembly (0x006a1c70..0x006a1e55, 483 bytes);
// not live-verified yet.
// Original: ESI = player, plain ret; single caller Player_ApplyModeChanges_Native
// (0x024f193f), which links/unlinks pending modes, calls Player_SelectViewMode,
// and THEN destroys removed modes (0x006a4310).
// Entry: game::Player_SelectViewMode (hooks/reimpl.cpp).
//
// 1. Walks player's active mode list (player + 0x04, next + 0x08):
//    - Highest vtable +0x20 wins player + 0x08 = vtable +0x24 (view camera).
//    - Highest vtable +0x44 wins player + 0x114/+0x118 = vtable +0x40 (reticle
//      offset; default (0, 0.25) when none has priority > -1).
// 2. Merges mode bitmasks into player + 0x10/+0x14 in ascending vtable +0x30
//    priority order (0 < prio < 100000) via vtable +0x34(&vals, &ignore_mask).
// 3. When player + 0x08 changed: calls FUN_006a5330(old_cam, player), computes
//    the player's camera-table slot, and calls CamSlot_SetCamera(slot, new_cam,
//    player).
//
// VR (vr/satellite_designator.hpp): when satellite_designator::route_to_slot1
// is true for player 0, PlayerModePda (vtable 0x00bce648) is excluded from
// player + 0x08 (slot 0 stays on CamHuman/CamCar so VR eyes remain grounded)
// and its CamPda is instead synced into g_CameraTable slot 1 via
// satellite_designator::sync_slot1 (cleared BEFORE Player_ApplyModeChanges
// destroys the removed PlayerModePda).
#pragma once

#include <cstdint>

namespace mc2vr::reimpl {

void Player_SelectViewMode(uint8_t *player);

}  // namespace mc2vr::reimpl
