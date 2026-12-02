#include "classcaption/pi_controller.h"

#include <algorithm>
#include <cmath>
#include <doctest.h>
#include <vector>

using namespace std;
using namespace classcaption;

namespace {

constexpr double kTargetDelayMs = 2500.0;
constexpr PiController::Settings kStepSettings{
    .base = 1000.0, .kp = 0.3, .ki = 0.1, .min = 500.0, .max = 3000.0};

// A model of the live pipeline under load. Each pass takes `pass_ms` of compute, and a new pass
// is due every `step_ms` of audio. When a pass takes longer than the step, the backlog grows by
// the difference; when the pipeline keeps up, the delay is just the pass time.
struct FakePipeline {
    double delay_ms = 0.0;

    double run_pass(double pass_ms, double step_ms) {
        delay_ms = max(pass_ms, delay_ms + pass_ms - step_ms);
        return delay_ms;
    }
};

// Runs `passes` control steps at a fixed pass time and returns the delay after each one.
vector<double> run(PiController& controller, FakePipeline& pipeline, double& step_ms,
                   double pass_ms, int passes) {
    vector<double> delays;
    for (int i = 0; i < passes; ++i) {
        const double delay = pipeline.run_pass(pass_ms, step_ms);
        step_ms = controller.update(delay - kTargetDelayMs);
        delays.push_back(delay);
    }
    return delays;
}

bool settled_near_target(const vector<double>& delays) {
    // Judge the last third, after the controller has had time to act.
    return all_of(delays.end() - static_cast<ptrdiff_t>(delays.size() / 3), delays.end(),
                  [](double delay) { return abs(delay - kTargetDelayMs) < 100.0; });
}

} // namespace

TEST_CASE("the step controller settles the delay near its target") {
    PiController controller(kStepSettings);
    FakePipeline pipeline;
    double step_ms = kStepSettings.base;
    // Passes take 1.2 s, longer than the 1 s base step, so the backlog grows until the step does.
    const vector<double> delays = run(controller, pipeline, step_ms, 1200.0, 45);
    CHECK(settled_near_target(delays));
    CHECK(step_ms == doctest::Approx(1200.0).epsilon(0.02));
}

TEST_CASE("the step controller recovers when the load jumps") {
    PiController controller(kStepSettings);
    FakePipeline pipeline;
    double step_ms = kStepSettings.base;
    run(controller, pipeline, step_ms, 1200.0, 45);
    // The board slows down: passes now take 2 s.
    const vector<double> delays = run(controller, pipeline, step_ms, 2000.0, 45);
    CHECK(settled_near_target(delays));
    CHECK(step_ms == doctest::Approx(2000.0).epsilon(0.02));
}

TEST_CASE("the controller output stays inside its limits") {
    PiController controller(kStepSettings);
    for (int i = 0; i < 100; ++i) {
        CHECK(controller.update(1e6) == kStepSettings.max);
    }
    for (int i = 0; i < 100; ++i) {
        CHECK(controller.update(-1e6) == kStepSettings.min);
    }
}

TEST_CASE("the integral does not wind up while the output is clamped") {
    PiController controller(kStepSettings);
    for (int i = 0; i < 1000; ++i) {
        controller.update(5000.0);
    }
    // A wound-up integral would hold the output at the limit for hundreds of passes. Without
    // windup the output leaves the limit on the first pass where the error turns around.
    CHECK(controller.update(-100.0) < kStepSettings.max);
}
