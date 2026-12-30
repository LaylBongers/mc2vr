// Hud_DrawQuad (0x00617c70..0x00617db7) — reimplementation.
//
// STATUS: transcribed (2026-12-30) from the disassembly; not live-verified yet.
// Ghidra plates: Hud_DrawQuad, GuiTextureTable_IsLoaded,
// GuiTextureTable_IsLoaded_Impl, LtiRenderer_Draw2DBatch.
// Notes: docs/hud.md, docs/depth_precision.md.
//
// Original: EAX = drawCtx ([[g_GuiMgr]+0x60]), XMM5 = cx, XMM6 = cy,
// XMM1 = size, stack = (depth, rgba, texHash, xScale, yScale), ret 0x14;
// build thread, called by Hud_DrawWorldMarkers / Hud_DrawPinnedMarkers.
// Entry: game::Hud_DrawQuad (hooks/reimpl.cpp).
//
// When texHash != 0, looks up texHash in the GUI texture hash table
// ([drawCtx+0x10]+0x408, capacity 0x100) via plaintext HashTable_FindSlot
// (0x008244e0), verifies the entry is loaded (*(uint8_t*)(entry + 0xc) != 0)
// — inlining GuiTextureTable_IsLoaded (0x006188f0 -> native mutated .text
// 0x006c7660 GuiTextureTable_IsLoaded_Impl) and avoiding the redundant hash
// lookups — and takes material = entry + 0x20. When texHash == 0, skips the
// lookup and draws with material = nullptr (LtiRenderer_Draw2DBatch defaults
// null to shell->viewportMaterial). Builds 4 stride-0x30 Vertex2D vertices
// centered at (cx, cy) with half-extents (size * xScale, size * yScale) and
// submits them via LtiRenderer_Draw2DBatch (vtbl slot 10, +0x28).
//
// VR (retires MC2_HUD_DRAWQUAD_EMIT MidHook @ 0x00617d91):
//   - calls world_markers::on_quad(g_PrimWriteCount::get(), cx, cy, hy, depth)
//     before depth conversion so stereo placement sees the original NDC depth;
//   - converts nonzero depth back to the stock sense via
//     reversed_z::stock_ndc_depth(depth) for the screen-space vertex shaders
//     (pinned markers' 0.0f is already nearest in the stock sense).
#pragma once

#include <cstdint>

namespace mc2vr::reimpl {

void Hud_DrawQuad(const void *drawCtx, float cx, float cy, float size, float depth, const float *rgba, uint32_t texHash,
                  float xScale, float yScale);

}  // namespace mc2vr::reimpl
