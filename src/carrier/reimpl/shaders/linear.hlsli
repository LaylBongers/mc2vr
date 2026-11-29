// The linear pipeline (conf shading=modern; docs/post_modern.md, step 2): the
// modern builds (MC2VR_SHADING_MODERN=1) light and blend in linear light. In
// the classic builds these are identities (the authored forms), so a source
// reads the same in both.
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
//     colour * extinction^2.2 + inscatter^2.2 (atmosphere, output_colour).
#ifndef MC2VR_LINEAR_HLSLI
#define MC2VR_LINEAR_HLSLI

#include "output.hlsli"

#ifndef MC2VR_SHADING_MODERN
#define MC2VR_SHADING_MODERN 0
#endif

static const float kGamma = 2.2;

// The pixel's authored (gamma-space) ambient, for linear_light; set by the
// shader before its direct lights.
static float3 g_linearAmbientRef = 0;
static float3 g_linearAmbientRefLin = 0;  // its decoded value, once per pixel

void set_linear_ambient(float3 ambient)
{
    g_linearAmbientRef = max(ambient, 0);
#if MC2VR_SHADING_MODERN
    g_linearAmbientRefLin = pow(g_linearAmbientRef, kGamma);
#endif
}

// An authored colour or texel, decoded in the modern builds, else as stored.
float3 lin(float3 g)
{
#if MC2VR_SHADING_MODERN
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
#if MC2VR_SHADING_MODERN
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
#if MC2VR_SHADING_MODERN
    return pow(max(radiance, 0) + g_linearAmbientRef, kGamma) - g_linearAmbientRefLin;
#else
    return radiance;
#endif
}

// A read of the scene behind (a copy of the scene buffer: linear light in the
// modern builds), re-encoded so a shader can blend it as authored.
float3 scene_read(float3 texel)
{
#if MC2VR_SHADING_MODERN
    return gam(texel);
#else
    return texel;
#endif
}

// The atmosphere, colour * extinction + inscatter, with `colour` linear in the
// modern builds (else authored). Modern builds: the authored extinction and
// inscatter carried into linear light so that no fog and full fog reproduce
// the authored result (the transmittance applied to the encoded value is
// extinction^2.2 in linear light, the inscatter decodes), and the haze in
// between adds in linear light: authored-space addition lifted the dark
// channels under strong inscatter (towards the sun) far more. The one rule for
// every atmosphere in the linear pipeline: the receivers, water, effects, sky
// and clouds (docs/post_modern.md).
float3 atmosphere(float3 colour, float3 extinction, float3 inscatter)
{
#if MC2VR_SHADING_MODERN
    return colour * pow(max(extinction, 0), kGamma) + lin(inscatter);
#else
    return colour * extinction + inscatter;
#endif
}

// The output clamp: the authored [1e-5, 32], decoded in the modern builds.
float3 output_range(float3 c)
{
#if MC2VR_SHADING_MODERN
    return clamp(c, pow(1e-5, kGamma), pow(kOutputMax, kGamma));
#else
    return min(max(c, 1e-5), kOutputMax);
#endif
}

// The final colour: the atmosphere and the output clamp.
float4 output_colour(float3 colour, float3 extinction, float3 inscatter, float alpha)
{
    return float4(output_range(atmosphere(colour, extinction, inscatter)), alpha);
}
#endif
