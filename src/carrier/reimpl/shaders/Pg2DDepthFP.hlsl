// Pg2DDepthFP (shader3.bin@0x2400) — reimplementation. The half-res depth
// fill: RenderShell_DrawTexturedQuad draws it from RenderShell_BeginHalfResPass
// with depth compare ALWAYS, writing the half-res depth from four taps of
// DepthBufferCopy (z/w) around the pixel, the farthest of them (conservative,
// so half-res particles aren't hidden by an edge's near side).
// Reversed-Z (docs/depth_precision.md): far is the smaller depth, so the
// farthest tap is the min, where the original takes the max. Otherwise,
// including the interface and the tap offsets (fixed, independent of the
// render size), it is the original's.

sampler2D depthTexture : register(s0);  // DepthBufferCopy: .x = z/w

// The original's def c0: x, w = the u offsets; y, z = the v offsets.
static const float4 kTaps = float4(-1.0 / 2304.0, -1.0 / 1296.0, 3.0 / 1296.0, 3.0 / 2304.0);

float4 main(float2 uv : TEXCOORD0, out float depth : DEPTH) : COLOR
{
    const float a = tex2D(depthTexture, uv + kTaps.xy).x;
    const float b = tex2D(depthTexture, uv + kTaps.xz).x;
    const float c = tex2D(depthTexture, uv + kTaps.wy).x;
    const float d = tex2D(depthTexture, uv + kTaps.wz).x;
    depth = min(min(a, b), min(c, d));
    return 0;
}
