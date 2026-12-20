// PgRainVP (shader3.bin@0x1fe190) — reimplementation. The rain overlay: a
// full-screen quad from a unit square (depth 0), its texture coordinates the
// square centred and scaled by rainFov around rainCenter. The one change: the
// depth under reversed-Z (screen_depth.hlsli); otherwise, including the
// interface, the original.

#include "screen_depth.hlsli"

float4 rainCenter : register(c0);
float4 rainFov : register(c1);

struct Out {
    float4 pos : POSITION;
    float2 uv : TEXCOORD0;
};

Out main(float4 pos : POSITION)
{
    Out o;
    const float2 centred = (pos.xy - 0.5) * 2.0;
    o.uv = rainFov.xy * centred + rainCenter.xy;
    o.pos = screen_depth(float4(pos.xy * 2.0 - 1.0, 0.0, 1.0));
    return o;
}
