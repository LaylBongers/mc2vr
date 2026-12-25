// debug_pose_tear=on: a torn-pose detector for the skinning input
// (docs/reverse_engineering/object_visibility.md "Skinning palette").
//
// The pose record's published bones (inst+0x1e4 -> +4: 0x20-byte
// {pos, serial +0xc, quat}, count inst+0x278) are single-buffered: written in
// place by AnimSystem_PublishBonePoses on the update thread (serial bumped
// per publish), read by the scene instance's slot 9 FUN_00474990 (render
// node 1) when it rebuilds the node matrices +0x2b8 that the palette is
// skinned from. Two MidHooks bracket that rebuild (entry 0x00474990, exit
// 0x00475039, the shared epilogue) and sample every bone's serial: a serial
// that changed during the rebuild (the publish ran concurrently) means the
// palette mixes two poses. The serial's parity means nothing (no seqlock:
// odd values showed in ~50% of rebuilds of a bug-free run). Counted
// for every instance and, separately, for the on-foot camera's target (the
// player); the player's torn rebuilds are also logged one by one (capped per
// window). Read-only. Log: "posetear:".
#pragma once

#include <cstdint>

namespace mc2vr::pose_tear {

// mc2vr.conf debug_pose_tear=on|off (default off). False on bad input.
bool set_enabled(const char *value);

// Installs the two MidHooks if enabled (render::install_early).
void install();

// Debug tap: the on-foot camera's target (CamHuman_Update, update thread).
void observe_target(uint32_t handle);

// The 10 s window (report poller).
void report_window();

} // namespace mc2vr::pose_tear
