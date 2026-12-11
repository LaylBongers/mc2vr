// The modern composite's calibration (reimpl/render/display_calibration.cpp,
// docs/post_modern.md step 3): over the authored ranges the sigmoid at x_mid
// gives the original chain's display value at the adapted level, with its slope
// per stop; and no input, however odd, gives a value out of range (it would
// reach every pixel of the frame).
#include <cmath>
#include <cstdio>
#include <limits>

#include "reimpl/render/display_calibration.hpp"
#include "reimpl/shaders/agx_curve.hlsli"

static int g_fail = 0;
#define CHECK(cond, ...)                                                          \
    do {                                                                          \
        if (!(cond)) {                                                            \
            g_fail++;                                                             \
            std::printf("FAIL %s:%d %s: ", __FILE__, __LINE__, #cond);            \
            std::printf(__VA_ARGS__);                                             \
            std::printf("\n");                                                    \
        }                                                                         \
    } while (0)

using mc2vr::reimpl::display_calibration;

// The original composite on a uniform area, in double, for a below 1 (where
// the local operator divides by a + 0.7).
static double classic(double a, const float *image, const float *filter)
{
    return filter[0] + (0.8 * a / (a + 0.7) * image[2] - filter[0]) * filter[1];
}

int main()
{
    for (float mix = 0.0f; mix <= 0.3f; mix += 0.05f)
        for (float exposure = 0.35f; exposure <= 0.501f; exposure += 0.01f)
            for (float tone = 0.9f; tone <= 1.11f; tone += 0.05f)
                for (float fx = 0.14f; fx <= 0.216f; fx += 0.015f)
                    for (float fy = 1.9f; fy <= 2.46f; fy += 0.05f) {
                        const float image[3] = {mix, exposure, tone}, filter[2] = {fx, fy};
                        const auto c = display_calibration(image, filter);
                        const double a = exposure * (1 + 0.2 * mix);
                        const double want = classic(a, image, filter), got = agx_curve(c.x_mid);
                        CHECK(std::fabs(got - want) < 1e-5, "%g %g %g %g %g: %g, not %g", mix, exposure, tone, fx,
                              fy, got, want);
                        const double h = 0.05;
                        const double slope = (classic(a * std::exp2(h), image, filter) -
                                              classic(a * std::exp2(-h), image, filter)) / (2 * h);
                        const double ours = (agx_curve(c.x_mid + c.per_stop * 0.05f) -
                                             agx_curve(c.x_mid - c.per_stop * 0.05f)) / 0.1;
                        CHECK(std::fabs(ours - slope) < 1e-3, "%g %g %g %g %g: slope %g, not %g", mix, exposure,
                              tone, fx, fy, ours, slope);
                    }

    const float inf = std::numeric_limits<float>::infinity(), nan = std::numeric_limits<float>::quiet_NaN();
    const float odd[] = {0.0f, -0.0f, 1e-30f, 0.2f, 1.0f, 2.45f, 50.0f, 1e30f, -0.7f, -1.0f, -1e30f, inf, -inf, nan};
    for (float i0 : odd) for (float i1 : odd) for (float i2 : odd) for (float f0 : odd) for (float f1 : odd) {
        const float image[3] = {i0, i1, i2}, filter[2] = {f0, f1};
        const auto c = display_calibration(image, filter);
        CHECK(c.x_mid > 0.0f && c.x_mid < 1.0f && c.per_stop >= 0.0303f && c.per_stop <= 0.2425f &&
                  c.saturation >= 1.0f && c.saturation <= 2.5f && c.unused == 0.0f,
              "%g %g %g %g %g: %g %g %g", i0, i1, i2, f0, f1, c.x_mid, c.per_stop, c.saturation);
    }

    if (g_fail == 0) std::printf("display_calibration: all checks passed\n");
    return g_fail != 0;
}
