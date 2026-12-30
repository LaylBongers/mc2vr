// Hud_DrawOffscreenIndicators & Hud_IndicatorNdcToPixels — see offscreen_indicators.hpp.

#include "reimpl/hud/offscreen_indicators.hpp"

#include <cstdint>

#include "game/camera.hpp"
#include "game/gui.hpp"
#include "game/hud.hpp"
#include "game/render_shell.hpp"
#include "game/vehicle.hpp"
#include "game/view_context.hpp"
#include "vr/hud.hpp"

namespace mc2vr::reimpl {

namespace {

using namespace game;

// 2*pi constant used by the arrow bob sine-table index (0x00d68ba4 = 0x40c90fdb).
using g_TwoPi_Offscreen = Global<float, 0x00d68ba4u>;

constexpr float kPi = 3.1415927f;  // 0x00b9285c (0x40490fdb)
constexpr uint32_t kOffscreenArrowTexHash = 0x1a837539u;

// Inlined World_ProjectToNdc (0x0046a630 + lazy gate 0x00516366 -> 0x0046a63f):
// transforms a world point by viewProj and divides by clip.w.
void project_world_to_ndc(const RenderShell *shell, uint32_t view, const float worldPos[3], float outNdc[3])
{
    const float pt[4] = {worldPos[0], worldPos[1], worldPos[2], 1.0f};
    float clip[4];
    D3DXVec4Transform(clip, pt, shell->views[view].ctx.viewProj);
    const float invW = 1.0f / clip[3];
    outNdc[0] = clip[0] * invW;
    outNdc[1] = clip[1] * invW;
    outNdc[2] = clip[2] * invW;
}

// Inlined Aabb_GetCorner (0x0057c4d0..0x0057c57b): returns corner `idx` (0..7)
// of an axis-aligned box {minX, minY, minZ, maxX, maxY, maxZ}.
void aabb_corner(const float aabb[6], int idx, float out[3])
{
    out[0] = (idx & 4) ? aabb[3] : aabb[0];
    out[1] = (idx & 2) ? aabb[4] : aabb[1];
    out[2] = (idx & 1) ? aabb[5] : aabb[2];
}

void draw_solid_rect(const float *rgba, void *screenInfo, float x0, float y0, float x1, float y1)
{
    Gui_DrawTexturedRect(rgba, 0.0f, screenInfo, x0, y0, x1, y1, 0u, 0.0f, 1.0f, 1.0f, 0.0f, 1.0f, 1.0f);
}

}  // namespace

void Hud_IndicatorNdcToPixels(const OffscreenIndicator *ind, uint32_t view, float scaleX, float scaleY,
                              const float *rgba, float minX, float minY, float minZ, float maxX, float maxY,
                              float maxZ)
{
    uint8_t *const guiMgr = g_GuiMgr::get();
    void *const screenInfo = *reinterpret_cast<void **>(guiMgr + kGuiMgrScreenInfo);
    if (screenInfo == nullptr) {
        return;
    }

    const float aabb[6] = {minX, minY, minZ, maxX, maxY, maxZ};

    // ---- OBB origin & orientation 0x00612820..0x006128bb ----
    float ndcMinX = 2.0f;
    float ndcMaxX = -2.0f;
    float ndcMinY = 2.0f;
    float ndcMaxY = -2.0f;
    float ndcMinZ = 2.0f;

    const float originX = ind->worldPos[0];
    const float originY = (maxY - minY) * -1.0f + ind->worldPos[1];
    const float originZ = ind->worldPos[2];
    const float quat[4] = {ind->quat[0], ind->quat[1], ind->quat[2], ind->quat[3]};

    // ---- project all 8 OBB corners 0x006128c0..0x00612b7a ----
    for (int i = 0; i < 8; ++i) {
        float corner[3];
        aabb_corner(aabb, i, corner);

        float qNorm[4];
        D3DXQuaternionNormalize(qNorm, quat);

        float rotMat[16];
        D3DXMatrixRotationQuaternion(rotMat, qNorm);
        rotMat[12] = 0.0f;
        rotMat[13] = 0.0f;
        rotMat[14] = 0.0f;
        rotMat[15] = 1.0f;

        float rotCorner[3];
        D3DXVec3TransformNormal(rotCorner, corner, rotMat);

        const float worldPt[4] = {
            rotCorner[0] + originX,
            rotCorner[1] + originY,
            rotCorner[2] + originZ,
            1.0f,
        };

        float clip[4];
        D3DXVec4Transform(clip, worldPt, render_shell_b()->views[view].ctx.viewProj);

        const float invW = 1.0f / clip[3];
        const float nx = clip[0] * invW;
        if (nx <= ndcMinX) ndcMinX = nx;
        if (ndcMaxX <= nx) ndcMaxX = nx;

        const float ny = (clip[1] * invW) * -1.0f;
        if (ny <= ndcMinY) ndcMinY = ny;
        if (ndcMaxY <= ny) ndcMaxY = ny;

        const float nz = clip[2] * invW;
        if (nz <= ndcMinZ) ndcMinZ = nz;
    }

    // ---- NDC bounds cull & pixel conversion 0x00612b80..0x00612c65 ----
    // VR (retired MC2_IND_NDC_WH_A @ 0x00612b91 & MC2_IND_NDC_WH_B @ 0x00612c7a):
    // map to the HUD layer's fixed 16:9 screen when active.
    const ViewContext &vc = render_shell_b()->views[view].ctx;
    const bool useLayout = hud::layout_16x9();
    const int32_t viewW = useLayout ? static_cast<int32_t>(hud::kLayoutW) : vc.vpW;
    const int32_t viewH = useLayout ? static_cast<int32_t>(hud::kLayoutH) : vc.vpH;
    const float wf = static_cast<float>(viewW);
    const float hf = static_cast<float>(viewH);

    if (ndcMinZ < 0.0f || ndcMinZ > 1.0f || ndcMinX > 1.0f || ndcMaxX < -1.0f || ndcMinY > 1.0f || ndcMaxY < -1.0f) {
        return;
    }

    const float x0 = (ndcMinX + 1.0f) * wf * 0.5f;
    const float x1 = (ndcMaxX + 1.0f) * wf * 0.5f;
    const float y0 = (ndcMinY + 1.0f) * hf * 0.5f;
    const float y1 = (ndcMaxY + 1.0f) * hf * 0.5f;

    const float bw = x1 - x0;
    const float bh = y1 - y0;
    float arm = ((bh <= bw) ? bh : bw) * 0.1f;
    if (arm < 2.0f) {
        arm = 2.0f;
    } else if (arm > 20.0f) {
        arm = 20.0f;
    }

    // ---- 4 L-shaped corner brackets 0x00612c66..0x0061311f ----
    const float armX = arm * scaleX;
    const float armY = arm * scaleY;
    const float negArmX = -0.0f - armX;
    const float negArmY = -0.0f - armY;
    const float thickX = scaleX * 2.0f;
    const float thickY = scaleY * 2.0f;

    if (x0 > negArmX && x0 <= wf + armX) {
        if (y0 > negArmY && y0 <= hf + armY) {
            draw_solid_rect(rgba, screenInfo, x0, y0, x0 + armX, y0 + thickY);
            draw_solid_rect(rgba, screenInfo, x0, y0, x0 + thickX, y0 + armY);
        }
        // Original uses literal 720.0f (0x00beaff0) on the bottom-left corner check (0x00612df9).
        if (y1 > negArmY && y1 <= armY + 720.0f) {
            draw_solid_rect(rgba, screenInfo, x0, y1 - thickY, x0 + armX, y1);
            draw_solid_rect(rgba, screenInfo, x0, y1 - armY, x0 + thickX, y1);
        }
    }

    if (x1 > negArmX && x1 <= wf + armX) {
        if (y0 > negArmY && y0 <= hf + armY) {
            draw_solid_rect(rgba, screenInfo, x1 - armX, y0, x1, y0 + thickY);
            draw_solid_rect(rgba, screenInfo, x1 - thickX, y0, x1, y0 + armY);
        }
        if (y1 > negArmY && y1 <= hf + armY) {
            draw_solid_rect(rgba, screenInfo, x1 - armX, y1 - thickY, x1, y1);
            draw_solid_rect(rgba, screenInfo, x1 - thickX, y1 - armY, x1, y1);
        }
    }
}

void Hud_DrawOffscreenIndicators(void *ctxRaw, uint32_t view)
{
    uint8_t *const guiMgr = g_GuiMgr::get();
    if (guiMgr == nullptr || guiMgr[4] == 0 || view == 0) {
        return;
    }

    void *const screenInfo = *reinterpret_cast<void **>(guiMgr + kGuiMgrScreenInfo);
    if (screenInfo == nullptr) {
        return;
    }

    // ---- camera class check & view context 0x0060fe59..0x0060ff0f ----
    const RenderShell *const shell = render_shell_b();
    const ViewContext &vc = shell->views[view].ctx;

    bool isMode3 = false;
    if (vc.camera != nullptr) {
        void *const camTable = *reinterpret_cast<void *const *>(g_CameraTablePtr);
        if (void *const ctrl = CameraTable_FindController(vc.camera, camTable)) {
            isMode3 = (Cam_GetClassId(ctrl) == 3);
        }
    }

    const float camPos[3] = {vc.cameraWorld[12], vc.cameraWorld[13], vc.cameraWorld[14]};
    const auto *const ctx = reinterpret_cast<const HudOffscreenContext *>(ctxRaw);
    const uint32_t bufIdx = 1u - static_cast<uint32_t>(ctx->activeBuf);

    const float scaleY = vc.uiScale;
    const float scaleX = shell->uiFactorH * scaleY;

    if (ctx->counts[bufIdx] == 0) {
        return;
    }

    // ---- per-indicator loop 0x0060ff20..0x006105d4 ----
    for (uint32_t i = 0; i < ctx->counts[bufIdx]; ++i) {
        const OffscreenIndicator &ind = ctx->indicator(i, bufIdx);

        float ndc[3];
        project_world_to_ndc(shell, view, ind.worldPos, ndc);
        float ndcX = ndc[0];
        float ndcY = ndc[1];
        const float ndcZ = ndc[2];

        if (isMode3) {
            if (ndcY < -0.85f) {
                ndcY = -0.85f;
            } else if (ndcY > 0.85f) {
                ndcY = 0.85f;
            }
            if (ndcX < -0.85f) {
                ndcX = -0.85f;
            } else if (ndcX > 0.85f) {
                ndcX = 0.85f;
            }
        }

        bool clamped = false;
        int32_t arrowDir = 0;
        if (ind.clampRadiusSq > 0.0f) {
            const float dx = ind.worldPos[0] - camPos[0];
            const float dz = ind.worldPos[2] - camPos[2];
            if (dx * dx + dz * dz <= ind.clampRadiusSq) {
                if (ndcY > 0.85f) {
                    arrowDir = 1;
                } else if (ndcY < -0.85f) {
                    arrowDir = -1;
                }
                if (ndcY < -0.85f) {
                    ndcY = -0.85f;
                } else if (ndcY > 0.85f) {
                    ndcY = 0.85f;
                }
                clamped = true;
            }
        }

        const bool onScreen =
            (ndcX >= -1.0f && ndcX <= 1.0f && ndcY >= -1.0f && ndcY <= 1.0f && ndcZ >= 0.0f && ndcZ <= 1.0f);

        // ---- NDC -> pixels 0x00610069..0x00610145 ----
        // VR (retired MC2_OFFSCREEN_IND_WH @ 0x0061007d): use the HUD layer's
        // fixed 16:9 size when active.
        const bool useLayout = hud::layout_16x9();
        const int32_t viewW = useLayout ? static_cast<int32_t>(hud::kLayoutW) : vc.vpW;
        const int32_t viewH = useLayout ? static_cast<int32_t>(hud::kLayoutH) : vc.vpH;
        const float wf = static_cast<float>(viewW);
        const float hf = static_cast<float>(viewH);

        float px = (ndcX + 1.0f) * wf * 0.5f;
        float py = (1.0f - ndcY) * hf * 0.5f + (-0.0f - ind.halfSize);

        if (clamped || isMode3) {
            const float minY = hf * 0.075f + ind.halfSize;
            const float maxY = hf * 0.925f - ind.halfSize;
            if (py < minY) {
                py = minY;
            } else if (py > maxY) {
                py = maxY;
            }
            if (isMode3) {
                const float minX = wf * 0.075f + ind.halfSize;
                const float maxX = wf * 0.925f - ind.halfSize;
                if (px < minX) {
                    px = minX;
                } else if (px > maxX) {
                    px = maxX;
                }
            }
        }

        // ---- pulse ring (flag bit 0) 0x00610146..0x0061023c ----
        if ((ind.flags & 1u) != 0 && onScreen) {
            const float phase = ctx->pulsePhase;
            const float pulseRadius = (phase + 1.0f) * ind.halfSize;
            const float rx = pulseRadius * scaleX;
            const float ry = pulseRadius * scaleY;
            const float pulseRgba[4] = {ind.pulseColor[0], ind.pulseColor[1], ind.pulseColor[2], 1.0f - phase};
            Gui_DrawTexturedRect(pulseRgba, 0.0f, screenInfo, px - rx, py - ry, px + rx, py + ry,
                                 g_OffscreenPulseTexHash::get(), 0.0f, 1.0f, 1.0f, 0.0f, 1.0f, 1.0f);
        }

        // ---- distance fade alpha 0x00610244..0x006102ec ----
        float alpha = 1.0f;
        const float dx = camPos[0] - ind.worldPos[0];
        float distSq = dx * dx;
        if ((ind.flags & 4u) == 0) {
            const float dz = camPos[2] - ind.worldPos[2];
            const float dy = camPos[1] - ind.worldPos[1];
            distSq = (distSq + dz * dz) + dy * dy;
        } else {
            const float dz = camPos[2] - ind.worldPos[2];
            distSq = distSq + dz * dz;
        }
        const float outerSq = ind.fadeOuterDist * ind.fadeOuterDist;
        const float innerSq = ind.fadeInnerDist * ind.fadeInnerDist;
        if (distSq > outerSq) {
            alpha = 0.0f;
        } else if (distSq > innerSq) {
            alpha = (outerSq - distSq) / (outerSq - innerSq);
        }

        const float rgba[4] = {ind.color[0], ind.color[1], ind.color[2], alpha};

        // ---- 3D OBB corner brackets (flag bit 1) 0x006102c3..0x00610360 ----
        if ((ind.flags & 2u) != 0) {
            const float boxRgba[4] = {rgba[0], rgba[1], rgba[2], alpha * 0.5f};
            Hud_IndicatorNdcToPixels(&ind, view, scaleX, scaleY, boxRgba, ind.aabb[0], ind.aabb[1], ind.aabb[2],
                                     ind.aabb[3], ind.aabb[4], ind.aabb[5]);
        }

        // ---- main icon & directional arrow 0x00610361..0x006105b5 ----
        if (onScreen) {
            const float hx = ind.halfSize * scaleX;
            const float hy = ind.halfSize * scaleY;
            Gui_DrawTexturedRect(rgba, 0.0f, screenInfo, px - hx, py - hy, px + hx, py + hy, ind.iconTexHash, 0.0f,
                                 1.0f, 1.0f, 0.0f, 1.0f, 1.0f);

            if (arrowDir == 1 || arrowDir == -1) {
                const float angle = (8192.0f / g_TwoPi_Offscreen::get()) * ctx->pulsePhase * kPi + 0.5f;
                const uint32_t sinIdx = static_cast<uint32_t>(static_cast<int32_t>(angle)) & 0x1fffu;
                const float sinTerm = 0.5f - g_SineTable::at(sinIdx);
                if (arrowDir == 1) {
                    const float bob = sinTerm * ind.halfSize * scaleY * -0.25f;
                    Gui_DrawTexturedRect(rgba, 0.0f, screenInfo, px - hx * 2.0f, (py - hy) + bob, px - hx,
                                         (hy + bob) + py, kOffscreenArrowTexHash, 0.0f, 1.0f, 1.0f, 0.0f, 1.0f, 1.0f);
                } else {
                    const float bob = sinTerm * ind.halfSize * scaleY * 0.25f;
                    Gui_DrawTexturedRect(rgba, 0.0f, screenInfo, hx + px, (py - hy) + bob, hx * 2.0f + px,
                                         (hy + bob) + py, kOffscreenArrowTexHash, 1.0f, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f);
                }
            }
        }
    }
}

}  // namespace mc2vr::reimpl
