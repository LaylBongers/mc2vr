// Hud_DrawOffscreenIndicators (0x0060fe20) & Hud_IndicatorNdcToPixels (0x00612800)
// — reimplementation.
//
// STATUS: transcribed (2026-12-30) from the disassembly; not live-verified yet.
// Ghidra plates: Hud_DrawOffscreenIndicators, Hud_IndicatorNdcToPixels.
// Notes: docs/hud.md, docs/reverse_engineering/view_blocks.md.
//
// Originals:
//   - Hud_DrawOffscreenIndicators (0x0060fe20..0x006105dd, stdcall ret 8):
//     RenderShell_EndSubView step 4 (build thread). Projects each active
//     off-screen / objective indicator to NDC, clamps to the screen edge when
//     in tactical camera mode (Cam_GetClassId == 3) or within clampRadiusSq,
//     converts to pixels using the view's W/H, and draws the pulse ring,
//     3D OBB corner brackets (via Hud_IndicatorNdcToPixels), main icon, and
//     up/down off-screen arrow.
//   - Hud_IndicatorNdcToPixels (0x00612800..0x0061312e, EAX=indicator,
//     EDX=view, 9 stack dwords, ret 0x24): transforms the indicator's 8 OBB
//     corners to NDC, converts the 2D NDC bounding box to pixels using the
//     view's W/H, and draws the 4 L-shaped corner brackets via
//     Gui_DrawTexturedRect.
// Entries: game::Hud_DrawOffscreenIndicators, game::Hud_IndicatorNdcToPixels
// (hooks/reimpl.cpp).
//
// VR (retires MC2_OFFSCREEN_IND_WH @ 0x0061007d, MC2_IND_NDC_WH_A @ 0x00612b91,
// MC2_IND_NDC_WH_B @ 0x00612c7a): when hud::layout_16x9() is active, both
// functions use the HUD layer's fixed 16:9 size (hud::kLayoutW x hud::kLayoutH)
// instead of the eye view's vpW x vpH.
//
// Callees: CameraTable_FindController (plaintext), Cam_GetClassId (vtbl +0x2c),
// Gui_DrawTexturedRect (startup-patched slot 0x024d2a54 -> gate 0x00412d97 ->
// plaintext 0x006178cc), D3DXQuaternionNormalize / D3DXMatrixRotationQuaternion /
// D3DXVec3TransformNormal / D3DXVec4Transform (IAT thunks).
// World_ProjectToNdc (0x0046a630, lazily patched slot 0x024d37c8 -> gate
// 0x00516366 -> plaintext 0x0046a63f) and Aabb_GetCorner (0x0057c4d0, plaintext
// AABB corner selector) are inlined directly.
#pragma once

#include <cstdint>

#include "game/hud.hpp"

namespace mc2vr::reimpl {

void Hud_DrawOffscreenIndicators(void *ctx, uint32_t view);
void Hud_IndicatorNdcToPixels(const game::OffscreenIndicator *ind, uint32_t view, float scaleX, float scaleY,
                              const float *rgba, float minX, float minY, float minZ, float maxX, float maxY,
                              float maxZ);

}  // namespace mc2vr::reimpl
