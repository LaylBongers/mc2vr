// The bloom chain in fp16 targets (docs/bloom.md).
//
// PgLtiBloom_CreateSurfaces creates the bloom pyramid (BlurHSurface%i,
// BlurVSurface%i) and the combiner as A16B16G16R16 render targets, 16-bit
// integers in [0,1], and the bloom passes pack their HDR values into them.
// The GPU filters those targets bilinearly, so it blends packed values and
// loses most of the glow of bright lights. The carrier creates them as
// A16B16G16R16F instead, and the reimplemented bloom passes
// (reimpl/shaders/bloom.hlsli) store their values linearly.
//
// The two go together: a linear pass writing a 16-bit integer target would
// clamp the bloom at 1. Filtered fp16 render targets are required (fatal
// without them).
#pragma once

#include <windows.h>
#include <d3d9.h>

namespace mc2vr::hooks::bloom_targets {

// At device creation (hooks/device.cpp), before the game creates anything:
// checks filtered A16B16G16R16F render-target support (fatal without).
void on_device(IDirect3DDevice9 *device);

// CreateTexture's format: A16B16G16R16F for an A16B16G16R16 render target
// created by PgLtiBloom_CreateSurfaces (`caller`: the call's return address),
// else `format` unchanged.
D3DFORMAT texture_format(D3DFORMAT format, DWORD usage, UINT width, UINT height, const void *caller);

} // namespace mc2vr::hooks::bloom_targets
