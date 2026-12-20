// Temporal filter of the network output (docs/poser_server.md "Temporal
// filter"): a one-euro filter (Casiez, Roussel & Vogel, CHI 2012) on each
// joint's 6D rotation, once per inference, before the body is solved. The
// form is the EgoPoser repo's (model_egoposer.py one_euro_filter on the
// predicted 6D, then Gram-Schmidt, which decode6d does here). Per joint the
// six components share one cutoff, from the norm of the filtered 6D
// derivative. Parameters derived by tools/egoposer_filter_fit.py; mirrored by
// tools/egoposer_features.py OneEuro6D (same constants).
#pragma once

#include <cstdint>

namespace mc2vr::poser {

inline constexpr double kFilterMinCutoff = 2.58;  // Hz
inline constexpr double kFilterBeta = 3.01;       // Hz per (1/s) of 6D speed
inline constexpr double kFilterDCutoff = 1.0;    // Hz: the speed estimate's low-pass (Casiez's default)

// One run of inferences: reset() at a run start (a gap), then operator()
// once per inference with the seconds since the previous one.
class OneEuro6D {
public:
    OneEuro6D(double min_cutoff = kFilterMinCutoff, double beta = kFilterBeta, double d_cutoff = kFilterDCutoff)
        : min_cutoff_(min_cutoff), beta_(beta), d_cutoff_(d_cutoff)
    {
    }
    void reset() { started_ = false; }
    // root[6] (root_orient) and pose[126] (pose_body) filtered in place.
    void operator()(float root[6], float pose[126], double dt);

private:
    double min_cutoff_, beta_, d_cutoff_;
    bool started_ = false;
    double y_[22][6] = {};
    double dx_[22][6] = {};
};

} // namespace mc2vr::poser
