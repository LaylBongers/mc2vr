// PgToneMappingFP (shader3.bin@0x24e990; docs/bloom.md,
// docs/reverse_engineering/post_chain.md) — reimplementation. The final post
// composite: motion blur, depth of field, bloom, local tone mapping, contrast,
// film grain and the monochrome grade, in one full-screen draw.
// The original unpacks blurMap (the combined bloom, alpha its luminance) and
// blurMap2 (the first bloom level, the scene ^2.5) from 16-bit integer targets
// (bloom.hlsli); this reads them linearly. Otherwise, including the interface
// and the original's own constants, it is the original's.

#include "bloom.hlsli"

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

    const float4 bloom = bloom_read(blurMap, i.uv);
    // abs(): SM3's log takes |x|, as the original's pow does.
    const float3 dofBlur = pow(abs(bloom_read(blurMap2, i.uv).rgb), 0.4);
    const float adapted = tex2D(luminanceMap, 0.5).x;

    // Depth of field: sharp inside the focus ranges, else the blurred level.
    const float viewDepth = projectParams.y / (depth.x - projectParams.x);
    const float2 focus = saturate((viewDepth - dofParams.yw) * dofParams.xz);
    const float sharp = max(filterParams.w, focus.x * focus.y);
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

    // Contrast, grain, then the grade by luminance.
    colour = saturate(lerp(filterParams.x, rgb, filterParams.y));
    const float4 grain = tex2D(grainyMap, i.grainUv);
    colour = saturate(grain.rgb * grain.a * filterParams.z + colour);
    const float4 grade = tex2D(monochromeMap, float2(dot(colour, float3(0.299, 0.587, 0.114)), 0));
    colour = lerp(colour, grade.rgb, grade.a);
    return float4(colour, dot(colour, float3(0.299, 0.587, 0.114)));
}
