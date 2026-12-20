// Reversed-Z mappings (docs/depth_precision.md): the scene's depth runs from
// near = 1 to far = 0 on a float depth buffer, with a finite far plane. The
// projection's depth terms, and the translation of the game's logical depth
// state (compare, bias, clear depth) into the physical state of a reversed
// surface. Header-only and dependency-free.

#pragma once

#include <cstdint>

namespace mc2vr::reversed_z {

// The depth row of a perspective projection (row-vector D3D convention,
// clip.w = view z): post-projection depth d = a + b / z.
struct DepthRow {
    float a;  // proj[10]
    float b;  // proj[14]
};

// The stock mapping (near -> 0, far -> 1): q = f / (f - n), a = q, b = -n q.
inline DepthRow standard_projection_row(float near_z, float far_z)
{
    const float q = far_z / (far_z - near_z);
    return {q, -(near_z * q)};
}

// The reversed mapping (near -> 1, far -> 0): a = -n / (f - n), b = n f / (f - n).
// b is the stock row's |b| bit for bit (n * q).
inline DepthRow reversed_projection_row(float near_z, float far_z)
{
    const float q = far_z / (far_z - near_z);
    return {-near_z / (far_z - near_z), near_z * q};
}

// Any depth row reversed in place: d' = 1 - d, i.e. (1 - a, -b). An
// involution; the clip volume 0 <= d <= 1 is the same set of points.
inline DepthRow mirrored_row(DepthRow r)
{
    return {1.0f - r.a, -r.b};
}

// The view depth back from a stored depth, as every depth reader linearises
// it (`y / (d - x)` with (x, y) = (a, b)); exact for any row d = a + b / z.
inline float linear_depth(DepthRow r, float d)
{
    return r.b / (d - r.a);
}

// The screen-space vertex shaders' depth (reimpl/shaders/screen_depth.hlsli):
// clip z of a literal stock depth, flipped to w - z while the bound surface
// is reversed (flag 1). As the shaders compute it: z + flag (w - 2z).
inline float screen_space_clip_z(float z, float w, float flag)
{
    return z + flag * (w - 2.0f * z);
}

// A literal NDC depth from stock-sense code that belongs in the screen-space
// convention: World_ProjectToNdc's depth for the HUD's world markers, which
// carries the view's reversed projection, back to the stock sense (1 - d).
inline float stock_ndc_depth(float reversed_d)
{
    return 1.0f - reversed_d;
}

// D3DCMPFUNC values (d3d9types.h), kept here so the header stays free of
// windows.h.
enum Compare : uint32_t {
    kCmpNever = 1,
    kCmpLess = 2,
    kCmpEqual = 3,
    kCmpLessEqual = 4,
    kCmpGreater = 5,
    kCmpNotEqual = 6,
    kCmpGreaterEqual = 7,
    kCmpAlways = 8,
};

// A depth compare as a reversed surface needs it: LESS <-> GREATER,
// LESSEQUAL <-> GREATEREQUAL; NEVER, EQUAL, NOTEQUAL, ALWAYS (and anything
// else) unchanged. An involution.
inline uint32_t reversed_compare(uint32_t func)
{
    switch (func) {
    case kCmpLess: return kCmpGreater;
    case kCmpGreater: return kCmpLess;
    case kCmpLessEqual: return kCmpGreaterEqual;
    case kCmpGreaterEqual: return kCmpLessEqual;
    default: return func;
    }
}

// True for the compares that order "smaller = nearer" (the stock sense).
inline bool is_less_family(uint32_t func)
{
    return func == kCmpLess || func == kCmpLessEqual;
}

// A depth test: the fragment passes `func` against the stored depth.
inline bool depth_test(uint32_t func, float fragment, float stored)
{
    switch (func) {
    case kCmpNever: return false;
    case kCmpLess: return fragment < stored;
    case kCmpEqual: return fragment == stored;
    case kCmpLessEqual: return fragment <= stored;
    case kCmpGreater: return fragment > stored;
    case kCmpNotEqual: return fragment != stored;
    case kCmpGreaterEqual: return fragment >= stored;
    default: return true;
    }
}

// D3DRS_DEPTHBIAS / D3DRS_SLOPESCALEDEPTHBIAS (float bits) for a reversed
// surface: negated, by the sign bit, so the translation is exact and an
// involution (a bias towards the viewer stays towards the viewer).
inline uint32_t reversed_bias_bits(uint32_t bits)
{
    return bits ^ 0x80000000u;
}

// A Clear's depth for a reversed surface: 1 - z (far 1 -> 0).
inline float reversed_clear_z(float z)
{
    return 1.0f - z;
}

} // namespace mc2vr::reversed_z
