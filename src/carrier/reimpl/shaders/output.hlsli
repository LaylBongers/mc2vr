// The receivers' final colour range (docs/shaders.md "Output clamp"): shared by
// the reimplemented receivers (included through shadow.hlsli).
//
// The PC shaders clamp their final colour to [1e-5, 30000]; the Xbox 360
// shaders clamp at 32 (Mercenaries2Remastered's Xbox comparison). 32 is used
// here, in both shadings: it bounds what a single pixel puts into the bloom
// (whose first downsample raises the scene to the power 2.5) and into the eye
// adaptation.
#ifndef MC2VR_OUTPUT_HLSLI
#define MC2VR_OUTPUT_HLSLI
static const float kOutputMax = 32;
#endif
