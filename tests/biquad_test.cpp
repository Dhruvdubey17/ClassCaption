#include "classcaption/biquad.h"

#include "classcaption/audio_source.h"

#include <cmath>
#include <doctest.h>
#include <numbers>
#include <span>
#include <vector>

using namespace std;
using namespace classcaption;

namespace {

constexpr int kCutoffHz = 100;

vector<float> sine(double hz, double seconds) {
    vector<float> samples(static_cast<size_t>(seconds * kSampleRate));
    for (size_t i = 0; i < samples.size(); ++i) {
        const double t = static_cast<double>(i) / kSampleRate;
        samples[i] = static_cast<float>(sin(2.0 * numbers::pi * hz * t));
    }
    return samples;
}

double rms(span<const float> samples) {
    double sum = 0.0;
    for (const float sample : samples) {
        sum += static_cast<double>(sample) * sample;
    }
    return sqrt(sum / static_cast<double>(samples.size()));
}

// Gain in dB of a sine after the filter, measured once the start-up transient has died out.
double gain_db(double hz) {
    const vector<float> input = sine(hz, 2.0);
    vector<float> output = input;
    HighPassBiquad(kCutoffHz, kSampleRate).process(output);
    const size_t settled = kSampleRate / 2;
    return 20.0 * log10(rms(span(output).subspan(settled)) / rms(span(input).subspan(settled)));
}

} // namespace

TEST_CASE("the high-pass filter removes DC") {
    vector<float> samples(kSampleRate, 0.5F);
    HighPassBiquad(kCutoffHz, kSampleRate).process(samples);
    CHECK(abs(samples.back()) < 1e-4F);
}

TEST_CASE("a 50 Hz hum is cut by about 12 dB") {
    // A second-order Butterworth high-pass at f0 gives |H|^2 = r^4 / (1 + r^4) with r = f / f0.
    // At r = 0.5 that is -12.3 dB.
    CHECK(gain_db(50.0) == doctest::Approx(-12.3).epsilon(0.03));
}

TEST_CASE("speech frequencies pass through the high-pass filter") {
    CHECK(abs(gain_db(1000.0)) < 0.1);
}

TEST_CASE("filtering in chunks gives the same output as one pass") {
    const vector<float> input = sine(50.0, 1.0);
    vector<float> whole = input;
    HighPassBiquad(kCutoffHz, kSampleRate).process(whole);

    vector<float> chunked = input;
    HighPassBiquad filter(kCutoffHz, kSampleRate);
    for (size_t start = 0; start < chunked.size(); start += 333) {
        filter.process(span(chunked).subspan(start, min<size_t>(333, chunked.size() - start)));
    }
    CHECK(chunked == whole);
}

TEST_CASE("a cutoff of 0 leaves audio unchanged") {
    const vector<float> input = sine(50.0, 0.1);
    vector<float> output = input;
    HighPassBiquad(0, kSampleRate).process(output);
    CHECK(output == input);
}
