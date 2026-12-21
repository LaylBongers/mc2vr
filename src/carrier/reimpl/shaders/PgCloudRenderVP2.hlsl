// PgCloudRenderVP2 (shader3.bin@0x9fb0) — reimplementation. Cloud render 2
// (docs/reverse_engineering/sky_clouds.md): the cloud plane, cQuad3.x wide at
// height cQuad3.z, through the sky matrix; TEXCOORD0 is the vertex's screen uv
// into the half-size mCloudOutRT, flipped in v.
//
// The one change, reversed-Z (docs/clouds.md#reversed-z): the original divides
// the clip xy by clip z, not w. With its sky depth terms (A' = 1.0000019,
// B' = -A') z = A'(w - 1), the stock-sense depth, close enough to w beyond a
// few units. The sky matrix now carries the mirrored terms (1 - A', -B'), so
// its z is w - z_stock (≈ 1): divided by that, the uv was the raw clip xy and
// each screen quadrant clamped to one corner of mCloudOutRT. Ours divides by
// w - z, the original's z exactly. Otherwise, including the interface, the
// original.

float4 g_ViewProjMtx[4] : register(c0);
float4 cQuad3 : register(c4);

struct Out {
    float4 pos : POSITION;
    float2 uv : TEXCOORD0;
};

Out main(float4 v : POSITION)
{
    Out o;
    const float4 p = float4(cQuad3.x * v.x, cQuad3.z, cQuad3.x * v.z, 1.0);
    const float4 clip = float4(dot(p, g_ViewProjMtx[0]), dot(p, g_ViewProjMtx[1]), dot(p, g_ViewProjMtx[2]),
                               dot(p, g_ViewProjMtx[3]));
    o.pos = clip;
    const float2 ndc = clip.xy * (1.0 / (clip.w - clip.z));
    const float2 uv = ndc * 0.5 + 0.5;
    o.uv = float2(uv.x, 1.0 - uv.y);
    return o;
}
