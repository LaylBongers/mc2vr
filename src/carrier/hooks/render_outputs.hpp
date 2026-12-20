// Hooks for vr/render_outputs (carrier-owned frame outputs).
#pragma once

namespace mc2vr::hooks {

// InlineHook-wrap PgLtiRendererPc_SetupRenderTargets + the CheckDevice
// device-restore MidHook (fatal on failure). The per-Present invariant check
// (vr/render_outputs.hpp) retakes anything they don't cover.
void install_render_outputs();

} // namespace mc2vr::hooks
