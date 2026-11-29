// PgBloomCombinerFP (shader3.bin@0x6ee0; docs/bloom.md) — reimplementation.
// Combines the four bloom levels, 0.6 * blurMap + 0.3 * blurMap2 + 0.08 *
// blurMap3 + 0.02 * blurMap4, and takes it to the power 0.4, undoing the
// first downsample's ^2.5. Alpha: its luminance (Rec. 709), which the tone
// mapping divides by as the local adaptation. The original unpacks its taps
// and packs its result (bloom.hlsli); this reads and stores them linearly.
// Otherwise, including the interface, it is the original's.

#ifndef MC2VR_SHADING_MODERN
#define MC2VR_SHADING_MODERN 0  // conf shading=modern (docs/post_modern.md): linear, broader weights
#endif

#include "bloom.hlsli"

sampler2D blurMap : register(s0);
sampler2D blurMap2 : register(s1);
sampler2D blurMap3 : register(s2);
sampler2D blurMap4 : register(s3);

float4 main(float2 uv : TEXCOORD0) : COLOR
{
#if MC2VR_SHADING_MODERN
    // Linear, and weighted towards the wider levels for a broad, soft glow
    // (calibration; sum 1, so the mix stays energy-conserving).
    const float3 bloom = 0.35 * bloom_read(blurMap, uv).rgb + 0.3 * bloom_read(blurMap2, uv).rgb +
                         0.2 * bloom_read(blurMap3, uv).rgb + 0.15 * bloom_read(blurMap4, uv).rgb;
#else
    const float3 sum = 0.3 * bloom_read(blurMap2, uv).rgb + 0.6 * bloom_read(blurMap, uv).rgb +
                       0.08 * bloom_read(blurMap3, uv).rgb + 0.02 * bloom_read(blurMap4, uv).rgb;
    // abs(): SM3's log takes |x|, as the original's pow does.
    const float3 bloom = pow(abs(sum), 0.4);
#endif
    return bloom_store(float4(max(bloom, 0.001), dot(bloom, float3(0.2126, 0.7152, 0.0722))));
}
