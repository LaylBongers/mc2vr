// Temporal filter of the network output — see filter.hpp.

#include "poser/filter.hpp"

#include <cmath>

namespace mc2vr::poser {

namespace {

// The exponential smoothing factor of a first-order low-pass at `cutoff` Hz
// for a step of dt s (Casiez et al.: alpha = 1 / (1 + tau / dt), tau = 1 / (2 pi fc)).
double alpha(double cutoff, double dt) { return 1.0 / (1.0 + 1.0 / (2.0 * M_PI * cutoff * dt)); }

} // namespace

void OneEuro6D::operator()(float root[6], float pose[126], double dt)
{
    float *row[22];
    row[0] = root;
    for (int j = 1; j < 22; j++) row[j] = pose + 6 * (j - 1);
    if (!started_) {
        for (int j = 0; j < 22; j++) {
            for (int k = 0; k < 6; k++) {
                y_[j][k] = row[j][k];
                dx_[j][k] = 0.0;
            }
        }
        started_ = true;
        return;
    }
    const double ad = alpha(d_cutoff_, dt);
    for (int j = 0; j < 22; j++) {
        double speed2 = 0.0;
        for (int k = 0; k < 6; k++) {
            dx_[j][k] += ad * (((double)row[j][k] - y_[j][k]) / dt - dx_[j][k]);
            speed2 += dx_[j][k] * dx_[j][k];
        }
        const double a = alpha(min_cutoff_ + beta_ * std::sqrt(speed2), dt);
        for (int k = 0; k < 6; k++) {
            y_[j][k] += a * ((double)row[j][k] - y_[j][k]);
            row[j][k] = (float)y_[j][k];
        }
    }
}

} // namespace mc2vr::poser
