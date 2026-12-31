// RenderShell_BuildSceneRecords (0x0085ac50..0x0085ad63) — reimplementation.
//
// STATUS: live; matches the original step by step, plus VR satellite view
// emission (views[2] from g_CameraTable slot 1 when satellite designator is
// active) and direct build_census taps.
// Ghidra plate: RenderShell_BuildSceneRecords.
// Original: ESI = RenderShell *shell (from [0x00dfb2f8]), plain `ret`.
// Entry: game/render_shell.hpp's declaration (hooks/reimpl.cpp).
#pragma once

namespace mc2vr::game {
struct RenderShell;
}

namespace mc2vr::reimpl {

void RenderShell_BuildSceneRecords(game::RenderShell *shell);

}  // namespace mc2vr::reimpl
