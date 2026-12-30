// Generic stereo 3D UI overlay & controller laser compositor (vr/UiPanel.hlsl,
// docs/menus.md, docs/hud.md).
//
// Renders any number of premultiplied-alpha 2D UI textures as perspective-
// correct 3D stereo quads in OpenXR eye space (head-locked VIEW space or
// anchored STAGE space) or in game world space (Space::World, optionally
// hardware depth-tested against the reversed-Z MSAA scene depth buffer), each
// with an optional anti-aliased cursor dot, followed by optional STAGE-space
// controller laser beam ribbons.
//
// Space::View and Space::Stage project directly from OpenXR eye poses +
// tracking_in_local, so they have no 3D scene-camera dependency (working in
// Main Menu, Loading, Pause, PDA, and live gameplay). Space::World projects
// through view_rewrite::pass_eye_camera() so in-world diegetic quads lock to
// scene geometry and depth-test cleanly against the world. Render thread only.
#pragma once

#include <windows.h>
#include <d3d9.h>

#include <cstdint>

#include "vr/vec_math.hpp"

namespace mc2vr::ui_compositor {

inline constexpr int kMaxQuads = 8;
inline constexpr int kMaxBeams = 2;

enum class Space : uint8_t {
    View,   // head-locked ahead of the viewer (distance, half_w, half_h)
    Stage,  // stage-space 3D quad (center, right, up, half_w, half_h)
    World,  // game world-space 3D quad via pass_eye_camera (optional depth_test & one_sided)
};

struct OverlayQuad {
    IDirect3DTexture9 *texture = nullptr;
    Space space = Space::View;
    // Space::View:
    float distance = 1.5f;
    // Space::Stage & Space::World:
    math::Vec3 center{};
    math::Vec3 right{1, 0, 0};
    math::Vec3 up{0, 1, 0};
    // All spaces:
    float half_w = 0.78f;
    float half_h = 0.44f;
    // Space::World:
    bool depth_test = false;  // depth-test (read-only) against scene depth (reversed-Z)
    bool one_sided = false;   // backface-cull so only front face (cross(right, up) toward viewer) draws
    // Optional shader-drawn pointer dot in [0, 1] UV space.
    bool has_cursor = false;
    bool cursor_only = false;  // skip sampling texture (may be nullptr); draw only the cursor dot
    float cursor_u = 0.5f;
    float cursor_v = 0.5f;
    bool trigger_down = false;
};

struct LaserBeam {
    math::Vec3 origin{};  // STAGE space
    math::Vec3 end{};     // STAGE space
    bool hit = false;
    bool trigger_down = false;
};

// Frame start (render thread): refresh cached eye poses / STAGE->LOCAL and
// clear this frame's quad & beam lists.
void begin_frame();
// True once at least one OpenXR eye pose has been seen.
bool ready();
// True once a STAGE -> LOCAL transform has been seen (needed for Space::Stage).
bool stage_ready();

void add_quad(const OverlayQuad &q);
void add_beam(const LaserBeam &b);

// After LtiRenderer_EndSubmit + grab_rings::draw (pass 1 = LEFT, 2 = RIGHT):
// draws all queued quads and beams into the eye's front surface in one state block.
void draw(uint32_t pass);

// A new D3D9 device (hooks/device.cpp): release cached shaders.
void on_device();

// 10 s window report (render_dump.cpp poller).
void report_window();

}  // namespace mc2vr::ui_compositor
