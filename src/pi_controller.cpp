#include "classcaption/pi_controller.h"

#include <algorithm>

using namespace std;

namespace classcaption {

double PiController::update(double error) {
    const double integrated = integral_ + error;
    const double candidate = output(integrated, error);
    if (candidate < settings_.min || candidate > settings_.max) {
        return clamp(output(integral_, error), settings_.min, settings_.max);
    }
    integral_ = integrated;
    return candidate;
}

double PiController::output(double integral, double error) const {
    return settings_.base + (settings_.kp * error) + (settings_.ki * integral);
}

} // namespace classcaption
