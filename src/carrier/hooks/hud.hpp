// Hooks for vr/hud (the HUD layer, docs/hud.md).
#pragma once

namespace mc2vr::hooks {

// MidHooks (2 marker-scale sites):
//   - Hud_DrawWorldMarkers / Hud_DrawPinnedMarkers UI-scale loads: restore the
//     stock eye-image UI scale while the 16:9 HUD layer is active.
void install_hud();

} // namespace mc2vr::hooks
