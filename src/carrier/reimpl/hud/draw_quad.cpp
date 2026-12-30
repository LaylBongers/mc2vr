// Hud_DrawQuad — see draw_quad.hpp.

#include "reimpl/hud/draw_quad.hpp"

#include <cstddef>
#include <cstdint>

#include "game/animation.hpp"
#include "game/pg_primitive.hpp"
#include "game/render_shell.hpp"
#include "vr/reversed_z_math.hpp"
#include "vr/world_markers.hpp"

namespace mc2vr::reimpl {

using namespace game;

void Hud_DrawQuad(const void *drawCtx, float cx, float cy, float size, float depth, const float *rgba, uint32_t texHash,
                  float xScale, float yScale)
{
    // ---- texture lookup 0x00617c82..0x00617cc2 ----
    // Inlines GuiTextureTable_IsLoaded (0x006188f0 -> native mutated .text
    // 0x006c7660 GuiTextureTable_IsLoaded_Impl), which checks HashTable_FindSlot
    // >= 0 and entry[0xc] != 0 in the same table ([drawCtx+0x10]+0x408, cap 0x100).
    const void *material = nullptr;
    if (texHash != 0) {
        const uint8_t *const table = *reinterpret_cast<const uint8_t *const *>(
            static_cast<const uint8_t *>(drawCtx) + 0x10);
        const uint32_t *const keys = reinterpret_cast<const uint32_t *>(table + 0x408);
        const int32_t slot = HashTable_FindSlot(texHash, keys, 0x100u);
        if (slot < 0) {
            return;
        }
        const uint8_t *const entry =
            *reinterpret_cast<const uint8_t *const *>(table + 8 + static_cast<size_t>(slot) * 4);
        if (entry[0xc] == 0) {
            return;
        }
        material = entry + 0x20;
    }

    // ---- 4-vertex quad build 0x00617cc3..0x00617d8f ----
    const float hx = size * xScale;
    const float hy = size * yScale;
    const float x0 = cx - hx;
    const float y0 = cy - hy;
    const float x1 = hx + cx;
    const float y1 = hy + cy;

    Vertex2D verts[4]{};
    verts[0].x = x0;
    verts[0].y = y0;
    verts[0].u = 0.0f;
    verts[0].v = 0.0f;

    verts[1].x = x0;
    verts[1].y = y1;
    verts[1].u = 0.0f;
    verts[1].v = 1.0f;

    verts[2].x = x1;
    verts[2].y = y0;
    verts[2].u = 1.0f;
    verts[2].v = 0.0f;

    verts[3].x = x1;
    verts[3].y = y1;
    verts[3].u = 1.0f;
    verts[3].v = 1.0f;

    for (Vertex2D &v : verts) {
        v.rgba[0] = rgba[0];
        v.rgba[1] = rgba[1];
        v.rgba[2] = rgba[2];
        v.rgba[3] = rgba[3];
        v.stripBreak = 0;
    }

    // ---- VR: world-marker tracking & reversed-Z depth flip (retired MC2_HUD_DRAWQUAD_EMIT @ 0x00617d91) ----
    world_markers::on_quad(g_PrimWriteCount::get(), cx, cy, hy, depth);
    // Reversed-Z (docs/hud.md, docs/depth_precision.md): the quad is drawn by
    // a screen-space vertex shader whose depth is a literal in the stock sense.
    // A world marker's depth is World_ProjectToNdc's, through the view's
    // reversed projection: convert back to the stock sense. Pinned markers' 0
    // (nearest) already is.
    if (depth != 0.0f) {
        depth = reversed_z::stock_ndc_depth(depth);
    }

    // ---- emit batch 0x00617d91..0x00617dad ----
    LtiRenderer_Draw2DBatch(render_shell_b(), verts, 4u, material, depth, 1u);
}

}  // namespace mc2vr::reimpl
