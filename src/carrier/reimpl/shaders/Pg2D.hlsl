// The game's screen-space quad vertex shaders — reimplementations, one source:
//   Pg2DVP (shader3.bin@0x2730): depth 0, TEXCOORD0.zw = InvViewport.xy;
//   Pg2DDepthVP (@0x25a0, MC2VR_2D_DEPTH): the vertex's own depth, colour;
//   PgAtmosphereVP (@0x2e70, MC2VR_2D_ATMOSPHERE): depth 0, the untransformed
//     uv in TEXCOORD0 and the transformed one in TEXCOORD2, no colour;
//   Pg2DDepthFilterVP (@0x22d0, MC2VR_2D_FILTER): depth 0, the uv untransformed,
//     TEXCOORD0.zw = InvViewport.xy / 4.
// Pixel position to clip space by InvViewport (xy scale, zw offset); the uv
// through UVMatrix's two rows as (u, v, 1). The one change: the depth under
// reversed-Z (screen_depth.hlsli). Otherwise, including the interface, the
// originals.

#include "screen_depth.hlsli"

#if defined(MC2VR_2D_FILTER)
float4 InvViewport : register(c0);
#else
float4 UVMatrix[2] : register(c0);
float4 InvViewport : register(c2);
#endif

struct In {
    float4 pos : POSITION;
    float4 uv : TEXCOORD0;
#if !defined(MC2VR_2D_ATMOSPHERE) && !defined(MC2VR_2D_FILTER)
    float4 colour : COLOR0;
#endif
};

struct Out {
    float4 pos : POSITION;
#if defined(MC2VR_2D_DEPTH)
    float2 uv : TEXCOORD0;
#elif defined(MC2VR_2D_ATMOSPHERE)
    float2 uv : TEXCOORD0;
    float2 uv2 : TEXCOORD2;
#else
    float4 uv : TEXCOORD0;
#endif
#if !defined(MC2VR_2D_ATMOSPHERE) && !defined(MC2VR_2D_FILTER)
    float4 colour : COLOR0;
#endif
};

#if !defined(MC2VR_2D_FILTER)
float2 transformed_uv(float2 uv)
{
    const float3 r = float3(uv, 1.0);
    return float2(dot(r, UVMatrix[0].xyw), dot(r, UVMatrix[1].xyw));
}
#endif

Out main(In i)
{
    Out o;
    float4 pos;
    pos.xy = i.pos.xy * InvViewport.xy + InvViewport.zw;
#if defined(MC2VR_2D_DEPTH)
    pos.zw = float2(i.pos.z, 1.0);
    o.uv = transformed_uv(i.uv.xy);
#elif defined(MC2VR_2D_ATMOSPHERE)
    pos.zw = float2(0.0, 1.0);
    o.uv = i.uv.xy;
    o.uv2 = transformed_uv(i.uv.xy);
#elif defined(MC2VR_2D_FILTER)
    pos.zw = float2(0.0, 1.0);
    o.uv = float4(i.uv.xy, InvViewport.xy * 0.25);
#else
    pos.zw = float2(0.0, 1.0);
    o.uv = float4(transformed_uv(i.uv.xy), InvViewport.xy);
#endif
    o.pos = screen_depth(pos);
#if !defined(MC2VR_2D_ATMOSPHERE) && !defined(MC2VR_2D_FILTER)
    o.colour = i.colour;
#endif
    return o;
}
