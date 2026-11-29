// PgCloudRenderFP1 (shader3.bin@0x9230; docs/post_modern.md) — reimplementation,
// built only for the linear pipeline (PgCloudRenderFP1_modern; conf
// shading=modern). Cloud render 1 (docs/reverse_engineering/sky_clouds.md): the
// cloud plane, drawn into the half-size mCloudOutRT, which cloud render 2
// (PgCloudRenderFP2, a texture copy) then alpha-blends into the scene buffer.
// Constant roles: src/game/clouds.hpp.
//
// The original marches 8 steps through the density texture for where the ray
// first enters the layer, shades the density there (1 / (1 + density x c9.w))
// plus a Cornette-Shanks phase term towards the sun, times the cloud colour,
// then applies the atmosphere from PgCloudRenderVP1 as the receivers' VS give
// it: colour x TEXCOORD3 (transmittance x sun x atmosphereData[6].x) +
// TEXCOORD4 (inscatter), clamped to [1e-5, 30000]. Alpha: density mapped to
// opacity, faded out radially.
//
// Here only the atmosphere changes: in linear light as the receivers'
// (atmosphere(), linear.hlsli), lin(colour x TEXCOORD3) + lin(TEXCOORD4) (the
// product decodes factor by factor, as in PgFXFP), re-encoded so mCloudOutRT
// keeps the authored encoding: cloud render 2 stays a scene twin, which decodes
// it. The march, shading and alpha are the original's (compiled with
// partial-precision hints, not reproduced).

#include "linear.hlsli"

float4 cQuad0 : register(c0);  // xyz: the view direction's origin (TEXCOORD0 - this)
float4 cQuad1 : register(c1);  // xz: the radial fade's centre (texture units)
float4 cQuad4 : register(c2);  // Cornette-Shanks: x 3(1-g^2)/(2(g^2+2)), y g^2+1, z -2g; w the phase strength
float4 cQuad5 : register(c3);  // the sun direction (normalized here, all four components)
float4 cQuad6 : register(c4);  // the cloud colour
float4 cQuad8 : register(c5);  // density -> opacity: saturate((d x + y) z + w)
float4 cQuad9 : register(c6);  // xy: the radial fade saturate(r^2 y + x); w: the density's darkening
sampler2D CloudMass : register(s0);

struct Input {
    float3 pos : TEXCOORD0;         // the plane point (camera-relative)
    float3 start : TEXCOORD1;       // the march, in texture space: x, z uv, y height
    float3 end : TEXCOORD2;
    float3 extinction : TEXCOORD3;  // transmittance x sun colour x atmosphereData[6].x
    float3 inscatter : TEXCOORD4;
};

float4 main(Input i) : COLOR
{
    // The march: where the height first falls below the density, between the
    // two samples around it (only the first step's crossing is kept: `searching`
    // is 0 after it, as the original's compare of a saturated value with 1).
    const float3 d = i.end - i.start;
    const float2 stepXz = d.xz * 0.125;
    float prev = tex2D(CloudMass, i.start.xz).x;
    float2 hit = i.end.xz;
    float searching = 1;
    float3 p = i.start;
    [unroll] for (int k = 0; k < 8; k++) {
        const float density = tex2D(CloudMass, d.xz * 0.125 + p.xz).x;
        const float f = saturate((p.y - prev) * (1 / (density - prev + 0.125)));
        hit = lerp(hit, f * stepXz + p.xz, searching);
        searching *= (1 - f >= 0) ? 0 : 1;
        p = d * 0.125 + p;
        prev = density;
    }
    const float mass = tex2D(CloudMass, hit).x;

    // Shading: the density's darkening and the phase function towards the sun.
    const float3 sunDir = cQuad5.xyz * rsqrt(dot(cQuad5, cQuad5));
    const float c = dot(normalize(i.pos - cQuad0.xyz), sunDir);
    const float phase = (c * c + 1) * cQuad4.x / pow(abs(cQuad4.z * c + cQuad4.y), 1.5);
    const float shade = 1 / (mass * cQuad9.w + 1);
    const float3 colour = shade * cQuad6.rgb + (phase * (shade * cQuad4.w)) * cQuad6.rgb;

    const float opacity = saturate((mass * cQuad8.x + cQuad8.y) * cQuad8.z + cQuad8.w) * (1 - searching);
    const float2 r = hit - cQuad1.xz;
    const float fade = saturate(cQuad9.y * dot(r, r) + cQuad9.x);

    const float3 hazed = gam(atmosphere(lin(colour * i.extinction), 1, i.inscatter));
    return float4(min(max(hazed, 1e-5), 30000), opacity * fade);
}
