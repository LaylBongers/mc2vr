// RenderShell_SetupViewports — see setup_viewports.hpp. Follows the original
// (0x0085a9b0-0x0085ab46) branch by branch; deviations: none intended.

#include "reimpl/render/setup_viewports.hpp"

#include "game/render_shell.hpp"
#include "vr/hud.hpp"

namespace mc2vr::reimpl {

namespace {

// [0x00bea694]: the original's 1/480 (float). A float product of two 24-bit
// mantissas is exact in x87's extended precision, so `(float)h * kInv480`
// rounds once, to the same bits as the original's cvtsi2ss + mulss.
constexpr float kInv480 = 0.0020833334f;

} // namespace

void RenderShell_SetupViewports(uint32_t mode, game::RenderShell *shell)
{
    const int32_t W = shell->renderW, H = shell->renderH;
    game::ViewContext &v0 = shell->views[0].ctx;
    game::ViewContext &v1 = shell->views[1].ctx;
    game::ViewContext &v2 = shell->views[2].ctx;

    if ((mode & 0xffff) != 2) {
        // ---- single view 0x85a9c7-0x85aa19 ----
        shell->viewCount = 1;
        v1.vpX = 0;
        v1.vpY = 0;
        v1.vpW = W;
        v1.vpH = H;
        v1.uiScale = (float)H * kInv480;
        v2.vpX = 0;
        v2.vpW = 0;
        v2.vpH = 0;
        v2.uiScale = 0.0f;
        v2.vpY = 0;
    } else {
        shell->viewCount = 2;
        if (shell->aspectMode == 0) {
            // ---- split, top/bottom halves 0x85aa2d-0x85aa9f ----
            const int32_t h2 = H / 2;
            v1.vpH = h2;
            v1.vpW = W;
            v1.vpX = 0;
            v1.vpY = 0;
            v1.uiScale = (float)h2 * kInv480;
            v2.vpX = 0;
            v2.vpY = h2;
            v2.vpW = W;
            v2.vpH = h2;
            v2.uiScale = (float)h2 * kInv480;
        } else {
            // ---- split, left/right halves 0x85aaa1-0x85ab0f ----
            const int32_t w2 = W / 2;
            v1.vpW = w2;
            v1.vpH = H;
            v1.vpX = 0;
            v1.vpY = 0;
            v1.uiScale = (float)H * kInv480;
            v2.vpH = H;
            v2.vpX = w2;
            v2.vpW = w2;
            v2.uiScale = (float)H * kInv480;
            v2.vpY = 0;
        }
    }

    // ---- the main viewport, view 0 0x85ab15-0x85ab42 ----
    v0.vpX = 0;
    v0.vpY = 0;
    v0.vpW = W;
    v0.vpH = H;
    v0.uiScale = (float)H * kInv480;
    shell->viewCount = (uint16_t)(shell->viewCount + 1);
    v0.postChain = 0;

    hud::on_viewports_set(reinterpret_cast<uint8_t *>(shell));  // VR: the HUD layer's UI scale / aspect mode
}

} // namespace mc2vr::reimpl
