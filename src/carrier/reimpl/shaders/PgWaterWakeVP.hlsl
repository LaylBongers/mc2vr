// The water wake map's vertex shaders — reimplementations, one source:
//   PgWaterWakeVP (shader3.bin@0x26f160): the position through WakeWorldUV,
//     the position and TEXCOORD0 passed on as TEXCOORD1 / TEXCOORD2;
//   PgWaterHeightMapVP (@0x261140, MC2VR_WATER_HEIGHTMAP): the same position,
//     TEXCOORD0's xy as TEXCOORD1.
// They draw into the wake textures. The one change: the depth under
// reversed-Z (screen_depth.hlsli), for a draw that ever depth-tests the scene
// depth; otherwise, including the interface, the originals.

#include "screen_depth.hlsli"

row_major float4x4 WakeWorldUV : register(c0);

struct Out {
    float4 pos : POSITION;
#if defined(MC2VR_WATER_HEIGHTMAP)
    float2 uv : TEXCOORD1;
#else
    float4 world : TEXCOORD1;
    float4 uv : TEXCOORD2;
#endif
};

Out main(float4 pos : POSITION, float4 uv : TEXCOORD0)
{
    Out o;
    o.pos = screen_depth(mul(pos, WakeWorldUV));
#if defined(MC2VR_WATER_HEIGHTMAP)
    o.uv = uv.xy;
#else
    o.world = pos;
    o.uv = uv;
#endif
    return o;
}
