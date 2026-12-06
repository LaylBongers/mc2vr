// PgBillboardTreeFP and PgBillboardTreeFP_fade (shader3.bin@0x2ff0 and
// @0x3790, one bytecode; docs/shaders.md) — reimplementation. Billboard
// trees: two billboard views blended, each with its own normal-map lookup
// rotated into the world. Two deliberate changes, in both shadings:
//   - the shadow: the original takes a single binary tap; this one uses the
//     game's own 9-tap filter (shadow.hlsli);
//   - the normal map's decode (view_normal): the original reads it as xyz,
//     but the shipped billboard normal maps are the game's two-channel
//     encoding (x in alpha, y in green, red and blue copies of green), as
//     every other normalMap (normal_map.hlsli). The original's normal was
//     (g, g, g) * 2 - 1: every texel along the tangent-space diagonal,
//     flipping to its opposite where green crosses 0.5, so the billboards
//     were lit unlike the modelled trees they stand in for
//     (docs/shaders.md "Normal maps").
// Everything else, including the interface, is the original's.

#ifndef MC2VR_SHADING_MODERN
#define MC2VR_SHADING_MODERN 0  // conf shading=classic|modern: the `_modern` symbols at the modern main
#endif

#include "shadow.hlsli"
#include "normal_map.hlsli"

sampler2D gDiffuseTexture : register(s0);
sampler2D gNormalmap : register(s2);
float4 materialData[3] : register(c93);  // [0] diffuse, [2] ambient

struct Input {
    float4 view0 : TEXCOORD0;       // x sin, z cos of view 0's rotation about Y; w = the views' blend
    float4 view1 : TEXCOORD1;       // x sin, z cos of view 1's rotation; w = view depth
    float4 uv : TEXCOORD2;          // view 0 (xy), view 1 (zw)
    float4 extinction : TEXCOORD3;  // atmosphere: colour * this + inscatter; w = alpha
    float4 inscatter : TEXCOORD4;   // w = shadow fade
    float3 worldPos : TEXCOORD5;
};

// The billboard normal map's tangent x against the view rotation below: the
// rotation takes tangent +x to (cos a, 0, -sin a), the camera's left in the
// game's left-handed world, and the quad draws the texture's +u (+x in the
// map) to the camera's left too: its corners on the camera's right
// (gBillboardData[3..6] x > 0) take the cell's smaller u ([7..10]; dumped
// live, 2026-12-06, all 29 sets). So the map's x is used as stored.
static const float kBillboardNormalXSign = 1;

// A billboard view's tangent-space normal (two-channel encoding, z towards
// the viewer: normal_map.hlsli), rotated about Y into the world.
float3 view_normal(float2 uv, float sinA, float cosA)
{
    float3 n = tangent_space_normal(tex2D(gNormalmap, uv));
    n.x *= kBillboardNormalXSign;
    return float3(n.x * cosA + n.z * sinA, n.y, n.z * cosA - n.x * sinA);
}

#if !MC2VR_SHADING_MODERN
float4 main(Input i) : COLOR
{
    const float3 n0 = view_normal(i.uv.xy, i.view0.x, i.view0.z);
    const float3 n1 = view_normal(i.uv.zw, i.view1.x, i.view1.z);
    const float3 normal = normalize(lerp(n0, n1, i.view0.w));
    const float3 ambient = ambient_cube(normal) * materialData[2].rgb;
    const float ndl = max(dot(normal, -globalLightData[0].xyz), 0);
    const float3 sun = sun_visibility(i.worldPos, i.view1.w, i.inscatter.w) * globalLightData[1].rgb * ndl;
    const float3 light = sun * materialData[0].rgb + ambient;
    const float4 albedo = lerp(tex2D(gDiffuseTexture, i.uv.xy), tex2D(gDiffuseTexture, i.uv.zw), i.view0.w);
    const float3 colour = light * albedo.rgb * i.extinction.rgb + i.inscatter.rgb;
    return float4(min(max(colour, 1e-5), kOutputMax), albedo.a * i.extinction.w);
}
#endif  // !MC2VR_SHADING_MODERN

#if MC2VR_SHADING_MODERN
// ---- The modern shading (modern.hlsli) ----
//
// A dielectric on the blended billboard normal: Burley diffuse with the
// energy split and GGX specular from the sun (fully shadowed; the family has
// no local lights); the material's ambient (the ambient cube x
// materialData[2]) at the normal through the split for the diffuse and,
// along the reflection vector and weighted by the split-sum fit, as the
// environment.
#include "modern.hlsli"

float3 cameraPos : register(c92);  // not in the original's interface; the game uploads it by name, per eye

static const float kTreeAlpha = 0.6;        // GGX alpha
static const float kTreeEnvStrength = 1.0;  // environment specular scale

float4 main(Input i) : COLOR
{
    const float3 n0 = view_normal(i.uv.xy, i.view0.x, i.view0.z);
    const float3 n1 = view_normal(i.uv.zw, i.view1.x, i.view1.z);
    const float3 normal = normalize(lerp(n0, n1, i.view0.w));
    const float3 view = normalize(cameraPos - i.worldPos);
    const PbrMaterial m = natural_surface(kTreeAlpha, normal, view);
    const float visibility = sun_visibility(i.worldPos, i.view1.w, i.inscatter.w);
    set_linear_ambient(ambient_cube(normal) * materialData[2].rgb, materialData[0].rgb);
    const LocalLights direct = direct_light_pbr(i.worldPos, normal, view, m, visibility);
    const float3 ambient = lin(ambient_cube(normal) * materialData[2].rgb);
    const float3 environment = lin(ambient_cube(reflect(-view, normal)) * materialData[2].rgb);
    const float4 albedo = lerp(tex2D(gDiffuseTexture, i.uv.xy), tex2D(gDiffuseTexture, i.uv.zw), i.view0.w);
    const float3 lit = dielectric_colour(lin(albedo.rgb), m, direct, ambient, environment,
                                         kTreeEnvStrength);
    return output_colour(lit, i.extinction.rgb, i.inscatter.rgb, albedo.a * i.extinction.w);
}
#endif  // MC2VR_SHADING_MODERN
