// PgToneMappingFP (shader3.bin@0x24e990; docs/bloom.md,
// docs/reverse_engineering/post_chain.md) — reimplementation. The final post
// composite: motion blur, depth of field, bloom, local tone mapping, contrast,
// film grain and the monochrome grade, in one full-screen draw.
// The original unpacks blurMap (the combined bloom, alpha its luminance) and
// blurMap2 (the first bloom level, the scene ^2.5) from 16-bit integer targets
// (bloom.hlsli); this reads them linearly. Otherwise, including the interface
// and the original's own constants, it is the original's.

// MC2VR_SHADING_MODERN=1 (conf shading=modern; docs/post_modern.md): the
// scene-linear display transform. The scene and the bloom pyramid hold linear
// light; the bloom is mixed in at a few percent; then AgX's sigmoid maps each
// channel to display (as the original's stretch and clip act per channel),
// calibrated per pixel from the game's own values so a uniform area at the
// adapted level, and the contrast per stop around it, land where the
// original's chain puts them, with the original's saturation gain. Highlights
// roll off to white instead of clipping. The game's grain and grade follow.
// The local tone mapping and the contrast stretch are gone.
#ifndef MC2VR_SHADING_MODERN
#define MC2VR_SHADING_MODERN 0
#endif

#include "bloom.hlsli"
#include "linear.hlsli"


sampler2D originalMap : register(s0);    // the scene
sampler2D luminanceMap : register(s1);   // 1x1: the adapted luminance
sampler2D grainyMap : register(s2);
sampler2D monochromeMap : register(s3);  // the grade, by luminance (a = its weight)
sampler2D blurMap : register(s4);
sampler2D blurMap2 : register(s5);
sampler2D depthMap : register(s6);       // x: stored depth, y: motion-blur mask

float4 imageParams : register(c0);       // x: bloom mix, y: exposure, z: tone scale
float4 filterParams : register(c1);      // x, y: contrast lerp, z: grain, w: DOF minimum sharpness
float4 projectParams : register(c2);     // depth linearization
float4 dofParams : register(c3);         // focus ranges (x = 1 / (y - x), z = 1 / (z - w))
float4 MotionBlurConstantX : register(c4);
float4 MotionBlurConstantY : register(c5);
float4 MotionBlurConstantW : register(c6);
float4 MotionBlurVelocityScale : register(c7);

#if MC2VR_SHADING_MODERN
static const float kBloomScale = 0.2;    // the mix: the environment's Amount (0.2-0.25) times this

// AgX's log encoding and its sigmoid (Troy Sobotka's AgX; the analytic
// polynomial fit in common use): log2 of the scene value over [kAgxMinEv,
// kAgxMaxEv], normalised to [0, 1], to a display-encoded value.
static const float kAgxMinEv = -12.47393, kAgxMaxEv = 4.026069;

float agx_curve(float x)
{
    const float x2 = x * x, x4 = x2 * x2;
    return 15.5 * x4 * x2 - 40.14 * x4 * x + 31.96 * x4 - 6.868 * x2 * x + 0.4298 * x2 + 0.1191 * x - 0.00232;
}

float agx_slope(float x)
{
    const float x2 = x * x, x4 = x2 * x2;
    return 93 * x4 * x - 200.7 * x4 + 127.84 * x2 * x - 20.604 * x2 + 0.8596 * x + 0.1191;
}

// The curve's inverse on [0, 1] (monotonic there, slope >= 0.106): Newton.
float agx_inverse(float d)
{
    float x = 0.6;
    [unroll] for (int k = 0; k < 6; k++) x = saturate(x - (agx_curve(x) - d) / agx_slope(x));
    return x;
}

// The original chain's display value for a uniform area at relative exposure
// a (its luminance x exposure / adapted): the local operator (whose
// neighbourhood is the area itself), the tone scale, the contrast stretch.
float classic_pre(float a)
{
    return 0.8 * a / (min(min(a, pow(abs(a), 0.7)), 10) + 0.7) * imageParams.z;
}

float classic_display(float a)
{
    return saturate(filterParams.x + (classic_pre(a) - filterParams.x) * filterParams.y);
}

// The display transform: linear scene colour (Rec. 709) to display-encoded.
// adapted: the eye adaptation's luminance, in the authored (re-encoded) units.
float3 display_transform(float3 c, float adapted)
{
    c = max(c, 0);
    // Calibration, from the game's values: the mid point is a uniform area at
    // the adapted level; there the AgX position x_mid gives
    // the original's display value, and the log-domain contrast k its slope
    // per stop (central difference over +-0.05 stop).
    // (On a uniform area the original's bloom, a lerp towards 1.2 x the area at
    // weight imageParams.x, brightens it by 1 + 0.2 x imageParams.x.)
    const float aMid = imageParams.y * (1 + 0.2 * imageParams.x);
    const float dMid = clamp(classic_display(aMid), 0.02, 0.98);
    const float slope = (classic_display(aMid * 1.0352649) - classic_display(aMid / 1.0352649)) / 0.1;
    const float xMid = agx_inverse(dMid);
    const float k = clamp(slope * (kAgxMaxEv - kAgxMinEv) / agx_slope(xMid), 0.5, 4);
    // The original's contrast stretch also multiplies the colour around the
    // grey: its saturation gain at the mid point (the stretch over the
    // pre-stretch level against the display level).
    const float saturation = clamp(filterParams.y * classic_pre(aMid) / dMid, 1, 2.5);

    // Each channel through the calibrated sigmoid, as the original's stretch
    // and clip act per channel: bright colours keep their hue, fire runs
    // through yellow to white as its channels saturate one by one, and
    // everything far enough above the adapted level goes white. The
    // original's exposure variable scales with the authored (gamma-space)
    // value, so the offset from the adapted level is counted in its stops:
    // log2 of the re-encoded channel over the (re-encoded) adapted measure;
    // one of those is 2.2 stops of linear light.
    const float3 stops = log2(max(c, 1e-8)) / kGamma - log2(max(adapted, 1e-4));
    const float3 x = saturate(xMid + stops * (k / (kAgxMaxEv - kAgxMinEv)));
    float3 d = saturate(float3(agx_curve(x.r), agx_curve(x.g), agx_curve(x.b)));
    // The original's saturation gain around the grey (display-encoded).
    const float luma = dot(d, float3(0.2126, 0.7152, 0.0722));
    return saturate(luma + (d - luma) * saturation);
}
#endif

struct Input {
    float2 uv : TEXCOORD0;
    float2 grainUv : TEXCOORD2;
    float2 pos : VPOS;
};

float4 main(Input i) : COLOR
{
    const float4 depth = tex2D(depthMap, i.uv);

    // Motion blur: the camera's reprojection velocity, masked by depth.y;
    // four taps along it from a per-pixel dither offset.
    // (3 - sqrt 5) / 2 and its complement, the golden ratio's: the original's
    // constants to the last float bit (the dither is a fraction of ~1e6).
    const float dither = frac(i.pos.y * i.pos.y * 0.3819660113 + i.pos.x * 0.6180339887);
    const float3 p = float3(i.uv, depth.x);
    const float w = dot(MotionBlurConstantW.xyz, p);
    const float2 projected = float2(dot(MotionBlurConstantX, float4(p, 1)), dot(MotionBlurConstantY, float4(p, 1)));
    const float2 velocity = (projected - i.uv * w) * (depth.y * MotionBlurVelocityScale.x);
    float2 tapUv = velocity * (dither * 0.25) + i.uv - velocity * 0.5;
    float3 scene = tex2D(originalMap, tapUv).rgb;
    for (int t = 0; t < 3; t++) {
        tapUv += velocity * 0.25;
        scene += tex2D(originalMap, tapUv).rgb;
    }

    const float adapted = tex2D(luminanceMap, 0.5).x;
    // Depth of field: sharp inside the focus ranges, else the blurred level.
    const float viewDepth = projectParams.y / (depth.x - projectParams.x);
    const float2 focus = saturate((viewDepth - dofParams.yw) * dofParams.xz);
    const float sharp = max(filterParams.w, focus.x * focus.y);

#if MC2VR_SHADING_MODERN
    // Linear light throughout: the blurred level, the scene, the bloom mixed in
    // at a few percent of the environment's authored amount; then the display
    // transform.
    float3 colour = lerp(bloom_read(blurMap2, i.uv).rgb, scene * 0.25, sharp);
    colour = lerp(colour, bloom_read(blurMap, i.uv).rgb, imageParams.x * kBloomScale);
    colour = display_transform(colour, adapted);
#else
    const float4 bloom = bloom_read(blurMap, i.uv);
    // abs(): SM3's log takes |x|, as the original's pow does.
    const float3 dofBlur = pow(abs(bloom_read(blurMap2, i.uv).rgb), 0.4);
    float3 colour = lerp(dofBlur, scene * 0.25, sharp);

    // Bloom.
    colour = lerp(colour, bloom.rgb * 1.2, imageParams.x);

    // Local tone mapping of the luminance in xyY: exposure over the adapted
    // luminance, divided by the neighbourhood's (the bloom's alpha).
    const float X = dot(colour, float3(0.4124, 0.3576, 0.1805));
    const float Y = dot(colour, float3(0.2126, 0.7152, 0.0722));
    const float Z = dot(colour, float3(0.0193, 0.1192, 0.9505));
    const float invSum = 1 / (X + Y + Z);
    const float cx = X * invSum, cy = Y * invSum;
    const float invAdapted = 1 / (adapted + 0.001);
    const float local = bloom.a * imageParams.y * invAdapted;
    const float mapped = Y * imageParams.y * invAdapted * 0.8 /
                         (min(min(local, pow(abs(local), 0.7)), 10) + 0.7);
    const float Yout = mapped * imageParams.z;
    const float perY = Yout / cy;
    const float3 XYZ = float3(cx * perY, Yout, (1 - cx - cy) * perY);
    const float3 rgb = float3(dot(XYZ, float3(3.2406, -1.5372, -0.4986)), dot(XYZ, float3(-0.9689, 1.8758, 0.0722)),
                              dot(XYZ, float3(0.0557, -0.204, 1.057)));

    // Contrast.
    colour = saturate(lerp(filterParams.x, rgb, filterParams.y));
#endif

    // Grain, then the grade by luminance.
    const float4 grain = tex2D(grainyMap, i.grainUv);
    colour = saturate(grain.rgb * grain.a * filterParams.z + colour);
    const float4 grade = tex2D(monochromeMap, float2(dot(colour, float3(0.299, 0.587, 0.114)), 0));
    colour = lerp(colour, grade.rgb, grade.a);
    return float4(colour, dot(colour, float3(0.299, 0.587, 0.114)));
}
