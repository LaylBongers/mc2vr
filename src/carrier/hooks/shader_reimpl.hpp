// Reimplemented pixel shaders replacing their originals: the shader
// counterpart of hooks/reimpl.hpp. The reimplementations are the HLSL in
// src/carrier/reimpl/shaders/ (compiled at build time by cmake/hlsl.cmake);
// this is the glue that puts them into the game (docs/shaders.md).
//
// The game creates every pixel shader through IDirect3DDevice9::CreatePixelShader
// from the bytecode in its shader containers. hooks/device.cpp hands each
// creation's bytecode to substitute_pixel_shader, which identifies the
// original by its FNV-1a hash (as tools/shader_hash.py and the censuses) and
// returns ours instead when it is reimplemented. The game keeps the object it
// gets back, so its state caches stay consistent. Our shaders keep the
// originals' interfaces (inputs, constant registers, samplers).
//
// Debug tools that hash bound shaders (debug_trace_shaders, camera_census) see our
// bytecode's hashes for replaced shaders.
#pragma once

#include <cstdint>

namespace mc2vr::hooks::shader_reimpl {

// conf `shading = classic | modern` (default modern). classic = the classic
// builds (the originals' math, with the fixes) and the game's own shaders
// elsewhere; modern = the `_modern` builds (MC2VR_SHADING_MODERN in
// reimpl/shaders/): the linear pipeline, while linear_pipeline(), else as
// classic. Must precede the shader creations. False if `value` isn't
// recognized.
bool set_shading(const char *value);

// The bytecode to create instead of `original` (a CreatePixelShader
// argument): ours (in the current shading) when the original is
// reimplemented, else `original`. At a non-stock shadow_resolution the 9-tap
// receivers' atlas texel constants are scaled, the originals' too, whichever
// shading (reimpl/render/shadow_surfaces.hpp).
const uint32_t *substitute_pixel_shader(const uint32_t *original);

// CreatePixelShader refused `used`, which substitute_pixel_shader returned
// for `original` and is not `original` itself (ours, or the texel-scaled
// original): fatal. A refused unmodified original is the game's own failure.
[[noreturn]] void on_substitute_failed(const uint32_t *original, const uint32_t *used, long hr);

// The vertex-shader counterparts (CreateVertexShader, slot 91): ours for a
// reimplemented original (the screen-space vertex shaders, whose depth follows
// reversed-Z's screen-space convention), else `original`; a refusal of ours
// is fatal; every creation recorded by object.
const uint32_t *substitute_vertex_shader(const uint32_t *original);
[[noreturn]] void on_vs_substitute_failed(const uint32_t *used, long hr);
void on_vs_created(const uint32_t *used, const void *object);
// `object` is one of our screen-space vertex shaders (thread-safe).
bool is_screen_space_vs(const void *object);

// The device created `object` for the game from `used` (what was finally
// created; every creation, ours or not). Recorded by object; a creation at a
// reused address replaces the record (a new serial).
void on_created(const uint32_t *used, const void *object);
struct ShaderInfo {
    const char *name;  // our registry name, or nullptr (the game's shader, or unknown)
    bool linear;       // a modern build drawing linear light (every modern build but the
                       // post chain's; hooks/linear_scene.hpp gives it no twin)
    uint32_t serial;   // the creation's serial (0: unknown object)
};
// O(1), thread-safe (creation on the load thread, binds on the render thread).
ShaderInfo info_of(const void *object);
// Our reimplementation's registry name for a created shader object, or
// nullptr (an original, or unknown).
const char *name_of(const void *object);
bool is_linear(const void *object);
// conf shading=modern with the fp16 bloom targets: the linear pipeline
// (docs/post_modern.md).
bool linear_pipeline();

// 10 s window report; logs only when something changed.
void report_window();

} // namespace mc2vr::hooks::shader_reimpl
