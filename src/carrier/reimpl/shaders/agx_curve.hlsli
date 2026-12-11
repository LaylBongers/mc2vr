// AgX's sigmoid (Troy Sobotka's AgX; the analytic polynomial fit in common
// use): the log2 of a scene value, normalised to [0, 1], to a display-encoded
// value. Compiled as HLSL by PgToneMappingFP_modern and as C++ by its CPU-side
// calibration (reimpl/render/display_calibration.cpp), which inverts it: keep
// to the common subset. (docs/post_modern.md, step 3)
#ifndef MC2VR_AGX_CURVE_HLSLI
#define MC2VR_AGX_CURVE_HLSLI

inline float agx_curve(float x)
{
    const float x2 = x * x, x4 = x2 * x2;
    return 15.5f * x4 * x2 - 40.14f * x4 * x + 31.96f * x4 - 6.868f * x2 * x + 0.4298f * x2 + 0.1191f * x - 0.00232f;
}

#endif
