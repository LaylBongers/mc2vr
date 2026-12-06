// The linear pipeline (conf shading=modern; docs/post_modern.md, step 2): the
// modern builds (MC2VR_SHADING_MODERN=1) light and blend in linear light. In
// the classic builds these are identities (the authored forms), so a source
// reads the same in both.
//
// The game's colours are authored for gamma-space lighting: textures, light
// and material colours are summed as stored. Here they are decoded (^2.2,
// extended above 1 for HDR values) and lit in linear light. Two authored
// looks are kept as they were:
//   - the diffuse light, analytically: a direct light of authored colour c on
//     a material of authored diffuse scale m0 (materialData[0]) over the
//     pixel's authored ambient a gets the linear diffuse intensity
//     (c m0 + a)^2.2 - a^2.2 (linear_diffuse; the classic sum is
//     albedo (c m0 + a)). Full light and full shadow then reproduce the
//     gamma-space sum exactly for any m0; everything between (N.L, overlapping
//     lights) adds up linearly. The specular has no authored sum: a light's
//     specular intensity is its decoded colour, c^2.2 (specular_light);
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

// The pixel's authored (gamma-space) ambient and the material's authored
// diffuse scale (materialData[0], 1 for the families without one), for
// linear_diffuse; set by the shader before its direct lights.
static float3 g_linearAmbientRef = 0;
static float3 g_linearAmbientRefLin = 0;  // its decoded value, once per pixel
static float3 g_linearDiffuseScale = 1;

void set_linear_ambient(float3 ambient, float3 diffuseScale = 1)
{
    g_linearAmbientRef = max(ambient, 0);
    g_linearDiffuseScale = max(diffuseScale, 0);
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

// A local light's specular intensity: its authored radiance (colour times
// falloff) decoded, c^2.2. The diffuse calibration would roughly double it
// (sun 1.2 over ambient 0.5: 2.99 instead of 1.49), a white veil that over the
// decoded (darker) albedos desaturated every lit surface; and it has no
// authored sum to reproduce.
float3 specular_light(float3 radiance)
{
#if MC2VR_SHADING_MODERN
    return pow(max(radiance, 0), kGamma);
#else
    return radiance;
#endif
}

// The sun's specular intensity at visibility v: its calibrated light (m0-free),
// scaled by the ratio decoded / calibrated at full light, sun^2.2 /
// ((sun + a)^2.2 - a^2.2), so that it is the decoded sun, sun^2.2, in full
// light and 0 in full shadow, and follows the calibrated shadow edge between.
// The ratio is the sun's alone: the local lights take specular_light.
float3 sun_specular_light(float3 sun, float visibility)
{
#if MC2VR_SHADING_MODERN
    const float3 c = max(sun, 0);
    const float3 a = g_linearAmbientRef, aLin = g_linearAmbientRefLin;
    return (pow(max(visibility * c, 0) + a, kGamma) - aLin) * pow(c, kGamma) / max(pow(c + a, kGamma) - aLin, 1e-4);
#else
    return visibility * sun;
#endif
}

// Linear light re-encoded.
float3 gam(float3 l)
{
    return pow(max(l, 0), 1 / kGamma);
}

// A direct light's authored radiance (colour times its falloff or visibility)
// as linear diffuse intensity times the material's diffuse scale, calibrated
// against the pixel's ambient (above): (c m0 + a)^2.2 - a^2.2, what
// reproduces the authored gamma-space diffuse sums. The caller applies no
// diffuse scale on top.
float3 linear_diffuse(float3 radiance)
{
#if MC2VR_SHADING_MODERN
    return pow(max(radiance, 0) * g_linearDiffuseScale + g_linearAmbientRef, kGamma) - g_linearAmbientRefLin;
#else
    return radiance * g_linearDiffuseScale;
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
