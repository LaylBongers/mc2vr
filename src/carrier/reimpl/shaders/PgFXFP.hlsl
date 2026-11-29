// PgFXFP (shader3.bin@0x1dd0d0; docs/post_modern.md) — reimplementation, built
// only for the linear pipeline (PgFXFP_modern; conf shading=modern). The effects:
// fire, explosions, smoke. The game's own vertex shader (PgFXVP @0x1dd640)
// stays: it gives the particle colour (TEXCOORD1), fog transmittance x the sun
// colour x atmosphereData[6].x (TEXCOORD5), the inscatter (TEXCOORD6) and a flag
// (TEXCOORD0.w): 1 for lit particles, 0 for the additive ones (the flames: no
// inscatter, alpha 0, so the premultiplied blend adds them).
// The original: colour = texel * particle colour * TEXCOORD5 + TEXCOORD6,
// clamped, premultiplied by its alpha. Here:
//   - the atmosphere in linear light, as the receivers' (atmosphere(),
//     linear.hlsli). TEXCOORD5 is the transmittance T times the authored light
//     (sun x scale), so the lit, unfogged particle is texel x colour x light
//     and the fogged one lin(that) x T^2.2 + lin(inscatter)
//     = lin(texel x colour x TEXCOORD5) + lin(TEXCOORD6): a product decodes
//     factor by factor, so T and the light needn't be separated;
//   - linear output, premultiplied after decoding (so the alpha stays right);
//   - the flames are emissive: TEXCOORD5 / the sun colour, i.e. without the
//     sun's tint, so fire looks the same at noon and at night. Smoke keeps it.
//     Their inscatter is 0 (the VS zeroes it), so they keep lin(colour) x T^2.2;
//   - the output clamp of 32 (output.hlsli), as the Xbox's PgFXFP.

#include "linear.hlsli"

sampler2D diffuseMap : register(s0);
// The sun colour: declared where every receiver has it. The game uploads it by
// name if this pass resolves it; else the register still holds the same view's
// value from the receivers drawn before the effects.
float4 globalLightData[2] : register(c9);

struct Input {
    float4 uvFlag : TEXCOORD0;      // xy uv, w 1 = lit, 0 = additive (flame)
    float4 colour : TEXCOORD1;
    float3 extinction : TEXCOORD5;  // transmittance x sun colour x atmosphereData[6].x
    float3 inscatter : TEXCOORD6;
};

float4 main(Input i) : COLOR
{
    const float4 c = tex2D(diffuseMap, i.uvFlag.xy) * i.colour;
    const bool flame = i.uvFlag.w < 0.5;
    const float3 light = flame ? i.extinction / max(globalLightData[1].rgb, 1e-4) : i.extinction;
    const float3 l = output_colour(lin(c.rgb * light), 1, i.inscatter, 0).rgb;
    return float4(l * c.a, c.a * i.uvFlag.w);
}
