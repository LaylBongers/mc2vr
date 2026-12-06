// The modern shading's shared parts (conf shading=modern; docs/shaders.md
// "Modern shading"): not in the game. The per-light BRDF is lights.hlsli's
// (add_pbr_light, local_lights_pbr, env_brdf_approx); this is what every
// modern family builds on it: the sun with the local lights, the view-side
// setup of a plain dielectric, and the ambient/environment split.
//
// The view direction needs the camera position (c92). Each family declares
// it; the game uploads it per eye wherever a shader declares one, also for
// the families whose original has none: it resolves constants by name from
// the shader object we hand it (the registry's kAddsCameraPos entries,
// hooks/shader_reimpl.cpp).

#ifndef MC2VR_MODERN_HLSLI
#define MC2VR_MODERN_HLSLI

#include "global_light.hlsli"
#include "lights.hlsli"

static const float kDielectricF0 = 0.04;  // the common dielectric's 4%
static const float3 kLuminance = float3(0.299, 0.587, 0.114);

// The direct light through the BRDF: the variant's local lights and the sun
// (globalLightData[0..1]) at its shadow visibility. Diffuse with the
// material's diffuse scale (set_linear_ambient); each light's specular in its
// own form (linear.hlsli: the local lights decoded, the sun by its ratio).
LocalLights direct_light_pbr(float3 worldPos, float3 normal, float3 view, PbrMaterial m, float visibility)
{
    LocalLights direct = local_lights_pbr(worldPos, normal, view, m);
    const float3 sun = globalLightData[1].rgb;
    add_pbr_lobes(direct, linear_diffuse(visibility * sun), sun_specular_light(sun, visibility),
                  -globalLightData[0].xyz, normal, view, m);
    return direct;
}

// Geometric specular anti-aliasing (docs/post_modern.md): the GGX alpha
// widened by the screen-space variance of the shading normal, so a lobe
// narrower than the normal's spread over a pixel no longer aliases
// (Kaplanyan, Hill, Patney, Lefohn 2016, "Stable Specular Highlights";
// Tokuyoshi, Kaplanyan 2019, "Improved Geometric Specular Antialiasing",
// whose listing gives the constants):
//   kernel² = min(2 sigma² (|ddx N|² + |ddy N|²), kappa)
//   alpha'  = sqrt(saturate(alpha² + kernel²))
// The lobe's alpha only: the direct specular, the environment fit and the
// reflection mip all read it; Burley keeps the material's roughness.
// `normal` is the final shading normal; call at the top level, before any
// dynamic branch (SM3 gradients are undefined inside one). Zero
// derivatives give alpha back.
static const float kSpecAaVariance = 0.25;   // sigma²: the pixel filter's screen-space variance
static const float kSpecAaThreshold = 0.18;  // kappa: the kernel roughness² clamp

float specular_aa_alpha(float alpha, float3 normal)
{
    const float3 du = ddx(normal);
    const float3 dv = ddy(normal);
    const float kernel2 = min(2 * kSpecAaVariance * (dot(du, du) + dot(dv, dv)), kSpecAaThreshold);
    return sqrt(saturate(alpha * alpha + kernel2));
}

// A plain dielectric (F0 = kDielectricF0) of GGX alpha `alpha`, seen along
// `view` (unit, towards the camera); the lobe filtered by the normal's
// variance (specular_aa_alpha: call at the top level).
PbrMaterial dielectric(float alpha, float3 normal, float3 view)
{
    PbrMaterial m;
    m.alpha = specular_aa_alpha(alpha, normal);
    m.f0 = kDielectricF0;
    m.roughness = sqrt(alpha);
    m.ndv = abs(dot(normal, view)) + 1e-5;
    m.specular = 1;
    m.f90 = 1;
    return m;
}

// A surface the game gives no specular data (no specular map: the terrain,
// vegetation, billboard trees, decals, the PgDiff families without Spec): a
// low-reflectance natural surface, Unreal's convention for it: F0 0.02 (as
// measured soil and vegetation) and the grazing reflectance tied to it, F90 =
// saturate(50 x 0.33 x F0) = 0.33, on the light's specular and the
// environment fit's grazing term alike. GGX alpha `alpha` (Burley's
// retro-reflection follows it). The full dielectric (F0 0.04, F90 1) put the
// GGX lobe's forward peak over sunlit ground seen low towards the sun (facet
// Fresnel ~0.13 at l.h 0.38, times the lobe's peak) which in linear light
// rivalled its colour; diffuse only took the sheen away entirely
// (docs/post_modern.md). Under trial (2026-11-29).
static const float kNaturalF0 = 0.02;

PbrMaterial natural_surface(float alpha, float3 normal, float3 view)
{
    PbrMaterial m = dielectric(alpha, normal, view);
    m.f0 = kNaturalF0;
    m.f90 = saturate(50 * 0.33 * kNaturalF0);
    return m;
}

// A plain dielectric surface lit: the albedo times the direct diffuse (the
// material's diffuse scale already in it: set_linear_ambient) and the ambient
// through the energy split (1 - EnvBRDF), plus the direct specular and the
// environment (the ambient along the reflection vector) weighted by the
// split-sum fit times envStrength. ambient and environment carry the
// material's ambient colour already.
float3 dielectric_colour(float3 albedo, PbrMaterial m, LocalLights direct, float3 ambient, float3 environment,
                         float envStrength)
{
    const float3 envBrdf = env_brdf_approx(m.f0, sqrt(m.alpha), m.ndv, m.f90) * m.specular;  // the filtered lobe
    return albedo * (direct.diffuse + ambient * (1 - envBrdf)) + direct.specular + environment * envBrdf * envStrength;
}

#endif
