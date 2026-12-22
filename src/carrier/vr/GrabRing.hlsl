// The grab indicator rings (vr/grab_rings.hpp; not a game shader): one
// camera-facing quad per ring, drawn on top of an eye image.
//
// Vertex: the corner's position relative to the eye (game world metres, so
// the ring is world-sized and scales with perspective), its uv in
// -kExtent..kExtent (the ring's outer edge at 1), the ring's shape and its
// colour. c0-c3: the eye's camera-relative clip rows (vr/grab_rings.cpp).
//
// Pixel: an annulus distance field, anti-aliased by its screen-space
// derivative (the target is multisampled, but one pixel-shader run per pixel
// would leave the curve aliased), over a faint dark halo for contrast on
// bright scenes. Output premultiplied (ONE / INVSRCALPHA), display-encoded
// colour (the front holds display values).

float4 eyeClip[4] : register(c0);  // clip_i = dot(eyeClip[i], (pos, 1))

struct VsIn {
    float3 pos : POSITION;    // relative to the eye camera
    float4 color : COLOR0;    // rgb, a = the ring's opacity
    float2 uv : TEXCOORD0;
    float4 shape : TEXCOORD1; // x = inner edge (uv), y = fill alpha, z = halo alpha
};

struct VsOut {
    float4 pos : POSITION;
    float2 uv : TEXCOORD0;
    float4 shape : TEXCOORD1;
    float4 color : TEXCOORD2;
};

VsOut vs_main(VsIn i)
{
    VsOut o;
    const float4 p = float4(i.pos, 1.0);
    o.pos = float4(dot(eyeClip[0], p), dot(eyeClip[1], p), dot(eyeClip[2], p), dot(eyeClip[3], p));
    o.uv = i.uv;
    o.shape = i.shape;
    o.color = i.color;
    return o;
}

static const float kHalo = 0.12;  // the halo's reach past both edges (uv)

float4 ps_main(VsOut i) : COLOR
{
    const float d = length(i.uv);
    const float aa = max(fwidth(d), 1e-4);
    const float inside = saturate((1.0 - d) / aa + 0.5);           // within the outer edge
    const float ring = inside * saturate((d - i.shape.x) / aa + 0.5);  // and outside the inner edge
    const float a = i.color.a * max(ring, inside * i.shape.y);
    const float halo = i.shape.z * saturate((1.0 + kHalo - d) / aa + 0.5) *
                       saturate((d - (i.shape.x - kHalo)) / aa + 0.5);
    // The ring over its halo, premultiplied (the halo is black).
    return float4(i.color.rgb * a, a + halo * (1.0 - a));
}
