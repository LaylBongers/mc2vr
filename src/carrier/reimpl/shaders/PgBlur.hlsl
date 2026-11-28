// PgBlurHFP (shader3.bin@0x7580) and PgBlurVFP (@0x80d0, MC2VR_BLUR_V=1;
// docs/bloom.md) — reimplementation. One pass of the bloom pyramid's
// separable blur: nine taps at k * blurScale (k = -4..4) along x (H) or y (V),
// weighted 0.05, 0.08, 0.1, 0.15, 0.24, ... (sum 1), colour only.
// The originals unpack every tap and pack the result (bloom.hlsli); these read
// and store the values linearly. Otherwise, including the interface, they are
// the originals'.

#ifndef MC2VR_BLUR_V
#define MC2VR_BLUR_V 0
#endif

#include "bloom.hlsli"

sampler2D diffuseMap : register(s0);
float4 blurScale : register(c0);  // xy: the tap step (a fraction of a texel)

static const float kWeights[5] = {0.24, 0.15, 0.1, 0.08, 0.05};  // |k| = 0..4

float4 main(float2 uv : TEXCOORD0) : COLOR
{
#if MC2VR_BLUR_V
    const float2 step = float2(0, blurScale.y);
#else
    const float2 step = float2(blurScale.x, 0);
#endif
    float3 sum = kWeights[0] * bloom_read(diffuseMap, uv).rgb;
    [unroll] for (int k = 1; k <= 4; k++) {
        sum += kWeights[k] * (bloom_read(diffuseMap, uv - k * step).rgb + bloom_read(diffuseMap, uv + k * step).rgb);
    }
    // Alpha: the original writes a raw 1, the top of its packing, which
    // unpacks to kBloomMax. No reader uses the pyramid's alpha (the combiner
    // takes rgb and makes its own).
    return float4(bloom_store(float4(sum, 0)).rgb, kBloomMax);
}
