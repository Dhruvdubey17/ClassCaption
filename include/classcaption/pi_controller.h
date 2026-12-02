#pragma once

namespace classcaption {

// Proportional-integral controller with output limits:
//     output = clamp(base + kp * error + ki * integral, min, max)
// The integral only grows while the output stays inside the limits (anti-windup), so the output
// leaves a limit as soon as the error turns around instead of first unwinding a huge integral.
class PiController {
  public:
    struct Settings {
        double base = 0.0;
        double kp = 0.0;
        double ki = 0.0;
        double min = 0.0;
        double max = 0.0;
    };

    explicit PiController(Settings settings) : settings_(settings) {}

    // One control step. Returns the output for this error.
    double update(double error);

  private:
    [[nodiscard]] double output(double integral, double error) const;

    Settings settings_;
    double integral_ = 0.0;
};

} // namespace classcaption
