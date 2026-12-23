// CamSlot_ComposeSettings (0x0070af10) — reimplementation.
//
// STATUS: transcribed (2026-12-20) from the disassembly; not live-verified yet.
// Ghidra plate: CamSlot_ComposeSettings. Notes: docs/first_person_camera.md.
// Original: stdcall(slot, dt), ret 8; called once per filled slot per frame
// from CameraTable_FillFromPose, after the slot camera's update.
// Entry: game::CamSlot_ComposeSettings (hooks/reimpl.cpp).
//
// Composes the slot entry's lens settings: the camera's settings record
// (Camera_GetSettings), copied; the three blend layers stepped toward it
// (DOF, fov, near/far); the record's near, far, fov and DOF replaced by the
// layers' outputs (fov plus the slot's +0x618); written into the entry.
//
// VR: the first-person camera's near (its own +0x5e0, set by its view) is
// the entry's near, past the near/far layer. That layer can hold a stored
// record (byte +0x158) whose near (0.3 m seen live) would clip the player's
// own body.
//
// Calls (original): Camera_GetSettings, CamRecord_Copy, CamSlotLayer_Blend x3,
// CamSlot_WriteEntrySettings.
#pragma once

#include "game/camera.hpp"

namespace mc2vr::reimpl {

void CamSlot_ComposeSettings(game::CamSlot *slot, float dt);

} // namespace mc2vr::reimpl
