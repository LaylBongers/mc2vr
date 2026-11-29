// PgSkyFP (shader3.bin@0x221b50; docs/post_modern.md) — reimplementation, built
// only for the linear pipeline (PgSkyFP_modern; conf shading=modern). The sky
// dome (docs/reverse_engineering/sky_clouds.md): drawn at 0.8 x far over the sky
// and everything beyond, it hazes the scene behind (colorMap, a copy of the
// scene buffer) into the sky colour (TEXCOORD2, PgSkyVP's inscatter along the
// dome ray: the atmosphere over nothing) by the linear depth from depthMap:
// t = 0 at 0.8 x far, 1 at 0.99 x far (projectParams). The original:
// lerp(scene, clamp(sky, 1e-5, 30000), t), opaque.
//
// As a scene twin (its output decoded) it read the copy, linear light, as if
// authored: the hazed scene came out decoded twice (at t = 0, scene^2.2).
// Here the blend is the atmosphere, extinction 1 - t and inscatter t x sky, in
// linear light as the receivers' (atmosphere(), linear.hlsli): the scene as
// stored x (1 - t)^2.2 + (t x sky)^2.2. The sky itself (t = 1) is the authored
// sky decoded, as the twin gave it.

#include "linear.hlsli"

float4 viewport : register(c0);       // zw = 1 / render size
float4 projectParams : register(c1);  // depth linearization y / (d - x); z = haze start, w = 1 / its length
sampler2D depthMap : register(s0);
sampler2D colorMap : register(s1);

float4 main(float3 sky : TEXCOORD2, float2 vpos : VPOS) : COLOR
{
    const float2 uv = (vpos + 0.5) * viewport.zw;
    const float depth = tex2D(depthMap, uv).x;
    const float3 scene = tex2D(colorMap, uv).rgb;
    const float t = saturate((projectParams.y * (1 / (depth - projectParams.x)) - projectParams.z) * projectParams.w);
    const float3 inscatter = min(max(sky, 1e-5), 30000);
    return float4(atmosphere(scene, 1 - t, t * inscatter), 1);
}
