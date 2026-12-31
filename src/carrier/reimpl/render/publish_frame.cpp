// LtiRenderer_PublishIfNewFrame — see publish_frame.hpp. Follows the original
// (0x0074ada0..0x0074adeb) step by step; deviations: none intended.

#include "reimpl/render/publish_frame.hpp"

#include "debug/build_census.hpp"
#include "game/render_shell.hpp"
#include "vr/gui_layers.hpp"
#include "vr/hud.hpp"
#include "vr/satellite_feed.hpp"
#include "vr/world_markers.hpp"

namespace mc2vr::reimpl {

using namespace game;

void LtiRenderer_PublishIfNewFrame(RenderShell *self)
{
    // ---- 0x74ada3-0x74adaf ----
    if (self->frame == self->publishedFrame) {
        return;
    }

    // ---- 0x74adb1-0x74adc0 ----
    if (self->listener != nullptr) {
        LtiListener_OnPublish(self->listener);
    }

    // ---- 0x74adc2-0x74add5 ----
    LtiRenderer_UnlockDynamicBuffers(self);
    self->r3f88 = 0;

    build_census::on_publish_call();  // debug tap (was MidHook at 0x0074add1)
    PgPrimitive_PublishFrame();

    // VR: publish HUD/layer/satellite/marker ranges with the record list (was MidHook at 0x0074add6).
    hud::on_publish();
    gui_layers::on_publish();
    satellite_feed::on_publish();
    world_markers::on_publish();
    build_census::on_publish_return();  // debug tap

    // ---- 0x74add6-0x74adeb ----
    if (self->frame != self->publishedFrame) {
        self->publishedFrame = self->frame;
    }
}

} // namespace mc2vr::reimpl
