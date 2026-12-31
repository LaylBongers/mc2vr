// Overhead satellite camera HDR-to-sRGB tonemap & subtle satellite grade blit
// (vr/satellite_feed.cpp).
//
// Samples the 640x360 A16B16G16R16F satellite HDR scene texture and outputs an
// opaque (alpha = 1.0) sRGB image into kPda's 1280x720 A8R8G8B8 render target
// beneath the 2D "Satellite overlay" widgets.

struct VsIn {
    float3 pos : POSITION;
    float2 uv : TEXCOORD0;
};

struct VsOut {
    float4 pos : POSITION;
    float2 uv : TEXCOORD0;
};

VsOut vs_main(VsIn i)
{
    VsOut o;
    o.pos = float4(i.pos, 1.0);
    o.uv = i.uv;
    return o;
}

sampler2D satTex : register(s0);
// x = exposure scale, y = desaturation blend (~0.25), z = contrast (~1.08),
// w = linear input (>0.5 for modern linear HDR pipeline, else classic HDR)
float4 satParams : register(c0);

float3 aces_filmic(float3 x)
{
    return saturate((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14));
}

float4 ps_main(VsOut i) : COLOR
{
    const float3 hdr = max(tex2D(satTex, i.uv).rgb, 0.0);
    float3 col;
    if (satParams.w > 0.5) {
        // Modern linear HDR scene: expose, filmic roll-off, sRGB display encode.
        const float3 mapped = aces_filmic(hdr * satParams.x);
        col = pow(max(mapped, 1e-6), 1.0 / 2.2);
    } else {
        // Classic authored HDR scene: expose with soft highlight roll-off.
        const float3 exposed = hdr * satParams.x;
        col = saturate(exposed / (exposed + 0.55));
    }

    // Subtle satellite surveillance grade: mild monochrome blend + crisp contrast.
    const float luma = dot(col, float3(0.2126, 0.7152, 0.0722));
    col = lerp(col, float3(luma, luma, luma), satParams.y);
    col = saturate((col - 0.5) * satParams.z + 0.5);
    return float4(col, 1.0);
}
