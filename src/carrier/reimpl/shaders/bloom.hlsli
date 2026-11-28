// The bloom chain's targets, linear (docs/bloom.md): shared by the
// reimplemented bloom passes in this directory.
//
// The originals keep the bloom in 16-bit integer targets (A16B16G16R16, [0,1])
// and pack each value into them: y <= 1 as 0.375 * y, the rest above as
// 0.375 + (y - 1)^(1/1.85) / 255, clamped at y - 1 = 11957; every reader
// unpacks it again. The GPU filters those targets bilinearly, so it blends the
// packed values, and the steep unpacking undercounts every bright texel it
// blends. The carrier creates the targets as fp16 instead (hooks/bloom_targets)
// and these passes store the values themselves: unpack(pack(y)) is exactly
// clamp(y, 0, kBloomMax), so that clamp is all that is kept of the packing.
// (The top is the unpacking's: its 0.625 clamp saturates at 1 + (0.625 *
// 255)^1.85, just below the packing's 1 + 11957.)
#ifndef MC2VR_BLOOM_HLSLI
#define MC2VR_BLOOM_HLSLI

static const float kBloomMax = 11871.73;  // the packing's range: unpack(1) = 1 + 159.375^1.85

// A bloom-target value as the originals' unpacking returns it.
float4 bloom_read(sampler2D map, float2 uv)
{
    return clamp(tex2D(map, uv), 0, kBloomMax);
}

// A value stored into a bloom target, in the packing's range.
float4 bloom_store(float4 v)
{
    return clamp(v, 0, kBloomMax);
}
#endif
