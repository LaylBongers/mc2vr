// PgLogLuminanceFP (shader3.bin@0x1de430; docs/post_modern.md) — reimplementation,
// built only for the linear pipeline (PgLogLuminanceFP_modern; conf shading=modern).
// The eye adaptation's first measure step: the scene's luminance (Rec. 601) as
// .x = ln(L + 0.001) and .y = L^2.5, averaged down the 16 -> 4 -> 1 chain into
// a geometric and a 2.5-power mean. In the linear pipeline the scene buffer
// holds linear light; the texel is re-encoded first, so the adaptation and its
// authored ranges stay in the units they were authored in. Otherwise, including
// the interface and the original's constants, it is the original's.

#include "linear.hlsli"

sampler2D diffuseMap : register(s0);

float4 main(float2 uv : TEXCOORD0) : COLOR
{
    const float lum = dot(gam(tex2D(diffuseMap, uv).rgb), float3(0.299, 0.587, 0.114));
    // ln via log2 * ln 2 (the original's constant to the last float bit); abs():
    // SM3's log takes |x|.
    return float4(log2(abs(lum + 0.001)) * 0.6931471806, exp2(log2(abs(lum)) * 2.5), 0, 0);
}
