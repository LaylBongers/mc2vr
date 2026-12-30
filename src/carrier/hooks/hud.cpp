// See hud.hpp.

#include "hooks/hud.hpp"

#include "game/addresses.h"
#include "game/render_shell.hpp"
#include "hooks/site.hpp"
#include "vr/hud.hpp"

namespace mc2vr::hooks {

namespace {

SafetyHookMid g_world_scale_mid, g_pinned_scale_mid;

// The two GUI readers that draw into the eye image (docs/hud.md,
// docs/reverse_engineering/view_blocks.md): restore the stock UI scale by
// writing raw float bit patterns to XMM0 (avoiding x87 state).
void eye_scale(safetyhook::Context &ctx, uintptr_t block_offset)
{
    if (!hud::layout_16x9()) return;
    const uint32_t bits = hud::eye_scale_bits((uint32_t)(block_offset / game::kRenderShellViewStride));
    if (bits != 0) ctx.xmm0.u32[0] = bits;
}
void world_markers_scale(safetyhook::Context &ctx)
{
    eye_scale(ctx, ctx.ecx);  // ECX = view index * 0xe80
}
void pinned_markers_scale(safetyhook::Context &ctx)
{
    eye_scale(ctx, ctx.edi);  // EDI = view index * 0xe80
}

} // namespace

void install_hud()
{
    // The UI scale is set by our RenderShell_SetupViewports (reimpl); these
    // give the two eye-image readers the stock scale back.
    create_mid(g_world_scale_mid, MC2_WORLDMARKERS_SCALE, world_markers_scale, "Hud_DrawWorldMarkers scale (HUD layout)");
    create_mid(g_pinned_scale_mid, MC2_PINNEDMARKERS_SCALE, pinned_markers_scale, "Hud_DrawPinnedMarkers scale (HUD layout)");
}

} // namespace mc2vr::hooks
