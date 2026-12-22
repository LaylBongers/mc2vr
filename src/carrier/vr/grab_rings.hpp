// The grab indicator rings (docs/interaction.md#indicators): a ring at every
// grab point the interaction system lists for the indicators (interaction::
// indicators: in range of a tracked palm, not held), highlighted per hand
// for what that hand's grab would activate.
//
//   - World-sized (kRingRadius metres) and camera-facing, so they scale with
//     perspective; drawn on top of the scene (no depth test).
//   - Both eye passes, each with the eye camera its main view was drawn with
//     (view_rewrite::pass_eye_camera), from one snapshot per frame (read in
//     pass 1, reused in pass 2: both eyes show the same set).
//   - Where: PgPrimitive_SubmitToGPU's submit_pass, after LtiRenderer_EndSubmit
//     (the world, post chain, tone map and world markers are in the front)
//     and before hud::composite, so the HUD panel stays on top of them.
//   - Device state: as hud::composite — a D3DSBT_ALL state block, the front as
//     RT0 without depth, every used state set, then the engine's RT0 / depth
//     rebound through the device hooks, Apply, reversed_z::reassert. The
//     engine's Dx9_* caches are never touched and match the device after.
//   - Shaders: vr/GrabRing.hlsl (vs_3_0 / ps_3_0), created on first use
//     through the device's direct paths (no substitution, no scene twin);
//     shaders survive Reset, so they are released only for a new device.
#pragma once

#include <cstdint>

namespace mc2vr::grab_rings {

// The ring's outer radius, metres (world-sized: perspective scales it).
inline constexpr float kRingRadius = 0.035f;

// After LtiRenderer_EndSubmit, before hud::composite (render thread);
// pass 1 = LEFT, 2 = RIGHT.
void draw(uint32_t pass);

// A new device (hooks/device.cpp hook_device): the old device's shaders are
// dropped; the new ones are created on first use.
void on_device();

// 10 s window report (render_dump.cpp poller: asks; the next pass 1 logs it).
void report_window();

} // namespace mc2vr::grab_rings
