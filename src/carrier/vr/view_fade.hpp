// The view fade (docs/vehicle_first_person.md "Transition"): the eye images
// darkened toward black by one alpha, over everything (the world, the grab
// rings, the HUD panel). Its owners set the alpha on the update thread (today
// the seat view's transitions; the wall fade is planned to use it,
// docs/vr_play_practice.md); the render thread draws it into each eye.
//
//   - Where: PgPrimitive_SubmitToGPU's submit_pass, after hud::composite.
//   - Draw: one full-target black quad, fixed function, alpha-blended; the
//     device state is saved and restored as hud::composite does (a
//     D3DSBT_ALL state block, the engine's RT0 / depth rebound through the
//     device hooks, reversed_z::reassert). Nothing is drawn at alpha 0.
#pragma once

#include <cstdint>

namespace mc2vr::view_fade {

enum Owner : uint32_t { kSeatView, kRoomScale, kOwners };

// Update thread: an owner's fade alpha, 0 (clear) .. 1 (black).
void set(Owner owner, float alpha);
// The drawn alpha: the largest owner's.
float alpha();

// Render thread, after hud::composite; pass 1 = LEFT, 2 = RIGHT.
void draw(uint32_t pass);

// 10 s window report (render_dump's poller).
void report_window();

} // namespace mc2vr::view_fade
