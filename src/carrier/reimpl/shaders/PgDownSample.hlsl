// PgDownSampleFP2 (shader3.bin@0x1d50a0) and PgDownSampleFP3 (@0x1d53e0;
// docs/bloom.md) — reimplementation. The bloom pyramid's 2:1 downsample: a
// box of four taps at the destination pixel's corners (+-1/2 viewport.zw).
//   PgDownSampleFP2 (MC2VR_DOWNSAMPLE_FIRST=1): the first level, from the
//     scene (the fp16 ColorBufferCopy), raised to the power 2.5: the bloom's
//     curve, undone by the combiner's ^0.4.
//   PgDownSampleFP3: the further levels, from the level above.
// The originals pack their output, and FP3 unpacks its taps (bloom.hlsli);
// these store and read the values linearly. Otherwise, including the
// interface, they are the originals'.

#ifndef MC2VR_DOWNSAMPLE_FIRST
#define MC2VR_DOWNSAMPLE_FIRST 0
#endif
#ifndef MC2VR_SHADING_MODERN
#define MC2VR_SHADING_MODERN 0  // conf shading=modern (docs/post_modern.md): FP2 without the ^2.5 curve
#endif

#include "bloom.hlsli"

sampler2D diffuseMap : register(s0);
float4 viewport : register(c0);  // zw: the source texel size

float4 tap(float2 uv)
{
#if MC2VR_DOWNSAMPLE_FIRST
    return tex2D(diffuseMap, uv);
#else
    return bloom_read(diffuseMap, uv);
#endif
}

#if MC2VR_DOWNSAMPLE_FIRST && MC2VR_SHADING_MODERN
// shading=modern: the scene is linear light, and single-pixel specular spikes
// (up to the output clamp, 32^2.2) would dominate a plain average: blocky
// blotches at bloom resolution and a haze over everything. The first
// downsample takes the luminance-weighted ("Karis") average instead, each tap
// weighted 1 / (1 + its luminance) (Jimenez, "Next-Generation Post Processing
// in Call of Duty: Advanced Warfare", 2014).
float4 karis_tap(float2 uv, inout float weight)
{
    const float4 c = tex2D(diffuseMap, uv);
    const float w = 1 / (1 + dot(c.rgb, float3(0.2126, 0.7152, 0.0722)));
    weight += w;
    return c * w;
}
#endif

float4 main(float2 uv : TEXCOORD0) : COLOR
{
    const float2 h = 0.5 * viewport.zw;
#if MC2VR_DOWNSAMPLE_FIRST && MC2VR_SHADING_MODERN
    float weight = 0;
    const float4 sum = karis_tap(uv + float2(-h.x, -h.y), weight) + karis_tap(uv + float2(h.x, -h.y), weight) +
                       karis_tap(uv + float2(-h.x, h.y), weight) + karis_tap(uv + float2(h.x, h.y), weight);
    return bloom_store(sum / weight);
#else
    const float4 box = 0.25 * (tap(uv + float2(-h.x, -h.y)) + tap(uv + float2(h.x, -h.y)) +
                               tap(uv + float2(-h.x, h.y)) + tap(uv + float2(h.x, h.y)));
#if MC2VR_DOWNSAMPLE_FIRST
    // abs(): SM3's log takes |x|, as the original's pow does.
    return bloom_store(pow(abs(box), 2.5));
#else
    return bloom_store(box);
#endif
#endif
}
