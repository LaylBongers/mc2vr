// The linear pipeline (conf shading=modern; docs/post_modern.md, step 2): shared by
// the modern receivers' `_linear` builds (MC2VR_LINEAR=1). In every other build
// these are identities, so the sources read the same in both.
//
// The game's colours are authored for gamma-space lighting: textures, light
// and material colours are summed as stored. Here they are decoded (^2.2,
// extended above 1 for HDR values) and lit in linear light. Two authored
// looks are kept as they were:
//   - the light intensities, analytically: a direct light of authored colour c
//     over the pixel's authored ambient a gets the linear intensity
//     (c + a)^2.2 - a^2.2 (linear_light). Full light and full shadow then
//     reproduce the gamma-space sum exactly; everything between (N.L, specular,
//     overlapping lights) adds up linearly;
//   - the atmosphere, at its endpoints: no fog keeps the surface, full fog
//     gives the authored inscatter; in between the haze adds in linear light,
//     colour * extinction^2.2 + inscatter^2.2 (output_colour).
#ifndef MC2VR_LINEAR_HLSLI
#define MC2VR_LINEAR_HLSLI

#include "output.hlsli"

#ifndef MC2VR_LINEAR
#define MC2VR_LINEAR 0
#endif

static const float kGamma = 2.2;

// The pixel's authored (gamma-space) ambient, for linear_light; set by the
// shader before its direct lights.
static float3 g_linearAmbientRef = 0;
static float3 g_linearAmbientRefLin = 0;  // its decoded value, once per pixel

void set_linear_ambient(float3 ambient)
{
    g_linearAmbientRef = max(ambient, 0);
#if MC2VR_LINEAR
    g_linearAmbientRefLin = pow(g_linearAmbientRef, kGamma);
#endif
}

// An authored colour or texel, decoded (MC2VR_LINEAR), else as stored.
float3 lin(float3 g)
{
#if MC2VR_LINEAR
    return pow(max(g, 0), kGamma);
#else
    return g;
#endif
}

// The direct specular's share of linear_light. The calibration reproduces the
// authored diffuse sums; the specular has no authored gamma-space sum, and the
// calibrated intensity roughly doubles it (sun 1.2 over ambient 0.5: 2.99
// instead of its decoded 1.49), a white veil that over the decoded (darker)
// albedos desaturates every sunlit surface. So the summed specular is scaled
// by the sun's ratio, decoded / calibrated: exact for the sun, the dominant
// light; the local lights' specular takes the same ratio (approximate). Per
// pixel, after the sum: a per-light conversion has no temps left in the
// eight-light variants under SM3's 32.
float3 specular_share(float3 sun)
{
#if MC2VR_LINEAR
    const float3 c = max(sun, 0);
    return pow(c, kGamma) / max(pow(c + g_linearAmbientRef, kGamma) - g_linearAmbientRefLin, 1e-4);
#else
    return 1;
#endif
}

// Linear light re-encoded.
float3 gam(float3 l)
{
    return pow(max(l, 0), 1 / kGamma);
}

// A direct light's authored radiance (colour times its falloff or visibility)
// as linear intensity, calibrated against the pixel's ambient (above): that
// is what reproduces the authored gamma-space diffuse sums.
float3 linear_light(float3 radiance)
{
#if MC2VR_LINEAR
    return pow(max(radiance, 0) + g_linearAmbientRef, kGamma) - g_linearAmbientRefLin;
#else
    return radiance;
#endif
}

// A read of the scene behind (a copy of the scene buffer: linear light in the
// linear builds), re-encoded so a shader can blend it as authored.
float3 scene_read(float3 texel)
{
#if MC2VR_LINEAR
    return gam(texel);
#else
    return texel;
#endif
}

// The final colour: the atmosphere and the output clamp. Linear builds: the
// authored extinction and inscatter carried into linear light so that no fog
// and full fog reproduce the authored result (the transmittance applied to the
// encoded value is extinction^2.2 in linear light, the inscatter decodes), and
// the haze in between adds in linear light: authored-space addition lifted the
// dark channels under strong inscatter (towards the sun) far more. The clamp is
// the authored 32, decoded.
float4 output_colour(float3 colour, float3 extinction, float3 inscatter, float alpha)
{
#if MC2VR_LINEAR
    const float3 l = colour * pow(max(extinction, 0), kGamma) + lin(inscatter);
    return float4(clamp(l, pow(1e-5, kGamma), pow(kOutputMax, kGamma)), alpha);
#else
    return float4(min(max(colour * extinction + inscatter, 1e-5), kOutputMax), alpha);
#endif
}
#endif
