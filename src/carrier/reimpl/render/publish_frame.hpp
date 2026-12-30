// LtiRenderer_PublishIfNewFrame (0x0074ada0) — reimplementation.
//
// STATUS: live; transcribed from 0x0074ada0..0x0074adeb.
// Ghidra plate: LtiRenderer_PublishIfNewFrame.
// Original: thiscall (ECX = g_RenderShell), plain `ret`; LtiRenderer_vtbl
// slot 2 (0x00bd38f0), called by RenderTask_PublishRecords (0x0046a300).
// Entry: game/render_shell.hpp's declaration (hooks/reimpl.cpp).
//
// If frame (+0x2be4) != publishedFrame (+0x2be8): notifies listener
// (+0x2ba0)->vtbl[3](), unlocks dynamic buffers via
// LtiRenderer_UnlockDynamicBuffers(self), zeroes r3f88 (+0x3f88), publishes the
// draw-record list via PgPrimitive_PublishFrame (0x00854da0), and updates
// publishedFrame.
//
// VR behavior inside it, as direct calls (replacing the MidHooks at
// 0x0074add1 and 0x0074add6):
//   - build_census::on_publish_call right before PgPrimitive_PublishFrame;
//   - hud::on_publish, gui_layers::on_publish, world_markers::on_publish, and
//     build_census::on_publish_return right after PgPrimitive_PublishFrame.
//
// Writes directly: self->r3f88, self->publishedFrame.
#pragma once

#include "game/render_shell.hpp"

namespace mc2vr::reimpl {

void LtiRenderer_PublishIfNewFrame(game::RenderShell *self);

} // namespace mc2vr::reimpl
