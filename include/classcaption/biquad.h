#pragma once

#include <span>

namespace classcaption {

// Second-order high-pass filter with RBJ Audio EQ Cookbook coefficients and a Butterworth Q,
// processed in transposed direct form II. The state carries across calls, so audio can arrive in
// chunks of any size. Used ahead of voice detection so fan and room hum don't open speech.
class HighPassBiquad {
  public:
    // A cutoff of 0 turns the filter into an exact pass-through.
    HighPassBiquad(int cutoff_hz, int sample_rate);

    // Filters `samples` in place.
    void process(std::span<float> samples);

  private:
    // The defaults are the identity filter: output = input.
    float b0_ = 1.0F;
    float b1_ = 0.0F;
    float b2_ = 0.0F;
    float a1_ = 0.0F;
    float a2_ = 0.0F;
    float z1_ = 0.0F;
    float z2_ = 0.0F;
};

} // namespace classcaption
