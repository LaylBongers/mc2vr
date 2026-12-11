// The calibration of the modern composite's display transform
// (PgToneMappingFP_modern, docs/post_modern.md, step 3): from the game's own
// composite constants, how the sigmoid is placed so that a uniform area at the
// adapted level, and the contrast per stop around it, land where the original's
// chain puts them. The same for every pixel of a frame, so the emitter
// (bloom_emit_passes.cpp) computes it once and uploads it.
#pragma once

namespace mc2vr::reimpl {

// Uploaded as the composite's displayTransform constant, in this order.
struct DisplayCalibration {
    float x_mid;       // the sigmoid's position at the adapted level, in (0, 1)
    float per_stop;    // positions per stop of the original's exposure variable
    float saturation;  // the gain around the grey, 1-2.5
    float unused;      // 0
};

// image: imageParams.xyz (bloom mix, exposure, tone scale); filter:
// filterParams.xy (the contrast stretch), as uploaded. The results are finite
// and within the ranges above for any input, NaN and infinities included.
DisplayCalibration display_calibration(const float *image, const float *filter);

} // namespace mc2vr::reimpl
