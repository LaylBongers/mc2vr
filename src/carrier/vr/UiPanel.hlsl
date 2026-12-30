// Stereo 3D UI surface & controller laser beam shaders (vr/hud.cpp, vr/vr_menu.hpp).
//
// Vertex: transforms eye-space positions (OpenXR eye space: +X right, +Y up,
// -Z forward, metres) by the eye's asymmetric perspective projection (c0..c3).
//
// Panel pixel shader: samples the premultiplied 1920x1080 HUD/menu texture and
// optionally composites a crisp anti-aliased VR pointer dot at cursor.xy (over
// a dark contrast ring) so the cursor sits at the exact depth of the panel.
//
// Beam pixel shader: soft glowing laser ribbon from controller aim pose to hit
// point, premultiplied alpha.

float4 eyeProj[4] : register(c0);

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
    const float4 p = float4(i.pos, 1.0);
    o.pos = float4(dot(eyeProj[0], p), dot(eyeProj[1], p), dot(eyeProj[2], p), dot(eyeProj[3], p));
    o.uv = i.uv;
    return o;
}

sampler2D hudTex : register(s0);
float4 cursorParams : register(c0);  // xy = uv, z = active (>0.5; >1.5 = cursor-only, skip hudTex), w = trigger down (>0.5)

float4 ps_panel(VsOut i) : COLOR
{
    float4 col = cursorParams.z > 1.5 ? float4(0.0, 0.0, 0.0, 0.0) : tex2D(hudTex, i.uv);
    if (cursorParams.z > 0.5) {
        // Aspect-corrected distance in 16:9 UV units (1.0 = full panel height).
        const float2 diff = (i.uv - cursorParams.xy) * float2(16.0 / 9.0, 1.0);
        const float d = length(diff);
        const float aa = max(fwidth(d), 0.0008);
        const bool down = cursorParams.w > 0.5;
        const float r_core = down ? 0.0075 : 0.0095;
        const float r_ring = r_core + 0.0032;
        const float core = saturate((r_core - d) / aa + 0.5);
        const float ring = saturate((r_ring - d) / aa + 0.5);
        const float3 core_rgb = down ? float3(0.45, 0.92, 1.0) : float3(1.0, 1.0, 1.0);
        const float ring_a = ring * 0.85;
        // White/cyan dot over dark contrast ring, premultiplied.
        const float3 c_rgb = core_rgb * core;
        const float c_a = max(core, ring_a);
        col = float4(c_rgb + col.rgb * (1.0 - c_a), c_a + col.a * (1.0 - c_a));
    }
    return col;
}

float4 beamParams : register(c0);  // rgb = color, a = hit (>0.5) ? 1.0 : 0.45

float4 ps_beam(VsOut i) : COLOR
{
    // uv.x in [-1, 1] across width, uv.y in [0, 1] from hand to tip.
    const float w = abs(i.uv.x);
    const float core = exp(-5.0 * w * w);
    const float fade_in = smoothstep(0.0, 0.12, i.uv.y);
    const float fade_out = beamParams.a > 0.7 ? 1.0 : smoothstep(1.0, 0.4, i.uv.y);
    const float a = saturate(core * fade_in * fade_out * beamParams.a);
    return float4(beamParams.rgb * a, a);
}
