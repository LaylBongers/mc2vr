// PgZPassWaterFP (shader3.bin@0x2721b0) — reimplementation. The water's pass
// into DepthBufferCopy: the water surface's own post-projection depth z/w
// (from the view record's depth rows, depthXform; per eye like the prepass,
// docs/view_rewrite.md), written where the water is in front of the stored
// depth and discarded elsewhere.
// Reversed-Z (docs/depth_precision.md): in front is the larger depth, so it
// keeps own >= stored, where the original keeps own <= stored (texkill on
// stored - own < 0). Otherwise, including the interface, it is the original's.

sampler2D depthMap : register(s0);         // DepthBufferCopy so far: .x = z/w
row_major float4x4 depthXform : register(c0);  // the view's VP rows (rows 2 and 3 used)
float4 viewport : register(c4);            // .zw: the screen-position-to-uv scale

float4 main(float4 world : TEXCOORD1, float2 pos : VPOS) : COLOR
{
    const float stored = tex2D(depthMap, pos * viewport.zw).x;
    const float own = dot(world, depthXform[2]) * (1.0 / dot(world, depthXform[3]));
    clip(own - stored);
    return float4(own, own, own, 1.0);
}
