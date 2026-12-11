// See display_calibration.hpp. Float math throughout, as a shader would do it.

#include "reimpl/render/display_calibration.hpp"

#include <cmath>

#include "reimpl/shaders/agx_curve.hlsli"

namespace mc2vr::reimpl {

namespace {

// AgX's log2 encoding covers [-12.47393, 4.026069] EV.
constexpr float kAgxEvRange = 4.026069f + 12.47393f;

// The central difference for the slope: +-0.05 stop.
constexpr float kSlopeStep = 1.0352649f;  // 2^0.05
constexpr float kSlopeStops = 0.1f;

// HLSL's clamp: NaN gives lo.
float clamp(float v, float lo, float hi)
{
    const float m = v > lo ? v : lo;
    return m < hi ? m : hi;
}

float agx_slope(float x)
{
    const float x2 = x * x, x4 = x2 * x2;
    return 93.0f * x4 * x - 200.7f * x4 + 127.84f * x2 * x - 20.604f * x2 + 0.8596f * x + 0.1191f;
}

// The curve's inverse on [0, 1] (monotonic there, slope >= 0.106): Newton.
float agx_inverse(float d)
{
    float x = 0.6f;
    for (int k = 0; k < 6; k++) x = clamp(x - (agx_curve(x) - d) / agx_slope(x), 0.0f, 1.0f);
    return x;
}

// The original chain's display value for a uniform area at relative exposure
// a (its luminance x exposure / adapted): the local operator (whose
// neighbourhood is the area itself), the tone scale, the contrast stretch.
float classic_pre(float a, const float *image)
{
    const float local = std::fmin(std::fmin(a, std::pow(std::fabs(a), 0.7f)), 10.0f);
    return 0.8f * a / (local + 0.7f) * image[2];
}

float classic_display(float a, const float *image, const float *filter)
{
    return clamp(filter[0] + (classic_pre(a, image) - filter[0]) * filter[1], 0.0f, 1.0f);
}

} // namespace

DisplayCalibration display_calibration(const float *image, const float *filter)
{
    // The mid point: a uniform area at the adapted level. (On a uniform area
    // the original's bloom, a lerp towards 1.2 x the area at weight
    // imageParams.x, brightens it by 1 + 0.2 x imageParams.x.)
    const float a_mid = image[1] * (1.0f + 0.2f * image[0]);
    const float d_mid = clamp(classic_display(a_mid, image, filter), 0.02f, 0.98f);
    const float slope = (classic_display(a_mid * kSlopeStep, image, filter) -
                         classic_display(a_mid / kSlopeStep, image, filter)) / kSlopeStops;

    DisplayCalibration out;
    // There the sigmoid gives the original's display value...
    out.x_mid = agx_inverse(d_mid);
    // ...and its log-domain contrast the original's slope per stop.
    out.per_stop = clamp(slope * kAgxEvRange / agx_slope(out.x_mid), 0.5f, 4.0f) / kAgxEvRange;
    // The original's contrast stretch also multiplies the colour around the
    // grey: its saturation gain at the mid point (the stretch over the
    // pre-stretch level against the display level).
    out.saturation = clamp(filter[1] * classic_pre(a_mid, image) / d_mid, 1.0f, 2.5f);
    out.unused = 0.0f;
    return out;
}

} // namespace mc2vr::reimpl
