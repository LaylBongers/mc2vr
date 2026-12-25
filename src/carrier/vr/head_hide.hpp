// Hiding the player's head in first person (docs/head_hiding.md): owner no
// see, shadow kept.
//
//   - Assets: the player models' head materials carry the material flag
//     first_person_hidden (serialized 0x1000, runtime
//     game::kMaterialFirstPersonHidden; the engine carries it through the
//     reimplemented PgMaterial_UnpackFlags, reimpl/render/material_flags.hpp).
//   - Per instance: while the on-foot first-person view runs for a
//     character, its scene instance gets its own copies of those materials
//     (the stock copy-on-write RenderObject_GetOwnedMaterial) with the material
//     `hidden` flag set: no scene or depth pre-pass draw, the shadow still
//     drawn. Other instances of the model (and every other view of the
//     character) keep the shared materials.
//   - When the view leaves first person (third person, the body_preview orbit,
//     a vehicle, a script or ragdoll camera), the `hidden` bits it set are
//     cleared; the copies stay, released with the instance.
//   - A new instance or model (a costume change builds a new instance) is
//     applied again; the old instance is only forgotten (it may be freed).
//
// Game thread throughout (the stock user of the getter, material animation,
// runs there too); the emitters read the table on the render thread, and a
// flag toggle is one u16 write.
#pragma once

#include <cstdint>

namespace mc2vr::head_hide {

// conf `head_hide`: "on" (default) or "off" (on_cameras_updated does
// nothing: no owned copies, no hidden flags). False if unrecognized.
bool set_enabled(const char *value);

// CamHuman_Update's first-person view ran this frame for the camera's target
// (the on-foot player character).
void on_first_person_view(uint32_t character);

// Once per game frame, after the cameras updated (CameraTable_FillLoop's
// return, hooks/head_hide.cpp): applies or clears the hide.
void on_cameras_updated();

// 10 s window report (render_dump's poller).
void report_window();

} // namespace mc2vr::head_hide
