// The linear pipeline's present-path encode (hooks/linear_scene.hpp; not a
// game shader): the scene buffer's linear light display-encoded, rgb^(1/2.2),
// the inverse of the scene twins' decode (hooks/ps_output_decode.hpp), clamped
// to the display range as the raw copy into the front clamps. ps_2_0, for the
// fixed-function screen quad it is drawn with.

sampler2D sceneMap : register(s0);

float4 main(float2 uv : TEXCOORD0) : COLOR
{
    const float4 c = saturate(tex2D(sceneMap, uv));
    return float4(pow(c.rgb, 1 / 2.2), c.a);
}
