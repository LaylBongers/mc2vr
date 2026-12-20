// The screen-space vertex shaders' depth convention under reversed-Z
// (docs/depth_precision.md). These shaders write literal depths in the stock
// sense (0 = nearest, 1 = far). The carrier sets mc2vrReversedDepth.x to 1
// while the bound depth surface is reversed (vr/reversed_z.cpp; register
// kReversedDepthRegister, c255, used by no original), 0 otherwise. Flipped,
// a literal NDC depth z lands at 1 - z (clip z' = w - z), which under the
// reversed compare passes and fails exactly where z did under the stock one.
float4 mc2vrReversedDepth : register(c255);

float4 screen_depth(float4 pos)
{
    pos.z = pos.z + mc2vrReversedDepth.x * (pos.w - 2.0 * pos.z);
    return pos;
}
