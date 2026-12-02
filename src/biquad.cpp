#include "classcaption/biquad.h"

#include <cmath>
#include <numbers>

using namespace std;

namespace classcaption {
namespace {

// Butterworth: the flattest passband a second-order filter can have.
constexpr double kButterworthQ = numbers::sqrt2 / 2.0;

} // namespace

HighPassBiquad::HighPassBiquad(int cutoff_hz, int sample_rate) {
    if (cutoff_hz == 0) {
        return;
    }
    const double w0 = 2.0 * numbers::pi * cutoff_hz / sample_rate;
    const double alpha = sin(w0) / (2.0 * kButterworthQ);
    const double cos_w0 = cos(w0);
    const double a0 = 1.0 + alpha;

    b0_ = static_cast<float>((1.0 + cos_w0) / 2.0 / a0);
    b1_ = static_cast<float>(-(1.0 + cos_w0) / a0);
    b2_ = b0_;
    a1_ = static_cast<float>(-2.0 * cos_w0 / a0);
    a2_ = static_cast<float>((1.0 - alpha) / a0);
}

void HighPassBiquad::process(span<float> samples) {
    for (float& sample : samples) {
        const float input = sample;
        const float output = (b0_ * input) + z1_;
        z1_ = (b1_ * input) - (a1_ * output) + z2_;
        z2_ = (b2_ * input) - (a2_ * output);
        sample = output;
    }
}

} // namespace classcaption
