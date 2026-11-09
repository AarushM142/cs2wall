#include "aim/Calibration.h"

#include <algorithm>
#include <cmath>

#include "aim/AimConfig.h"

namespace cs2wall::aim {

const char* toString(FitStatus s) {
  switch (s) {
    case FitStatus::Ok: return "ok";
    case FitStatus::TooFewSamples: return "too few samples";
    case FitStatus::BadSample: return "invalid sample";
    case FitStatus::NoMovement: return "the view did not respond to the injected input";
    case FitStatus::SignMismatch: return "samples disagree on direction";
    case FitStatus::Nonlinear: return "response is not proportional to counts (pointer acceleration?)";
    case FitStatus::Implausible: return "implausible degrees per count";
  }
  return "?";
}

ScaleFit fitScale(const std::vector<CalibrationSample>& samples) {
  ScaleFit fit;
  fit.samples = static_cast<int>(samples.size());
  if (fit.samples < kMinCalibrationSamples) return fit;  // TooFewSamples

  double sumCD = 0.0, sumCC = 0.0, sumAbsD = 0.0;
  for (const CalibrationSample& s : samples) {
    if (!std::isfinite(s.counts) || !std::isfinite(s.degrees) || s.counts == 0.0f) {
      fit.status = FitStatus::BadSample;
      return fit;
    }
    sumCD += static_cast<double>(s.counts) * s.degrees;
    sumCC += static_cast<double>(s.counts) * s.counts;
    sumAbsD += std::fabs(static_cast<double>(s.degrees));
  }
  if (sumAbsD < 1e-6) {
    fit.status = FitStatus::NoMovement;
    return fit;
  }
  const double k = sumCD / sumCC;
  if (!std::isfinite(k) || k == 0.0) {
    fit.status = FitStatus::SignMismatch;  // movement that cancels out is not a usable measurement
    return fit;
  }

  float worst = 0.0f;
  for (const CalibrationSample& s : samples) {
    const double expected = k * s.counts;
    if ((expected > 0.0) != (s.degrees > 0.0f) || s.degrees == 0.0f) {
      fit.status = (s.degrees == 0.0f) ? FitStatus::Nonlinear : FitStatus::SignMismatch;
      return fit;
    }
    worst = std::max(worst, static_cast<float>(std::fabs(s.degrees - expected) / std::fabs(expected)));
  }
  fit.maxRelativeResidual = worst;
  fit.degreesPerCount = static_cast<float>(k);
  if (worst > kMaxScaleResidual) {
    fit.status = FitStatus::Nonlinear;
    return fit;
  }
  const float a = std::fabs(fit.degreesPerCount);
  if (a < kMinPlausibleDegPerCount || a > kMaxPlausibleDegPerCount) {
    fit.status = FitStatus::Implausible;
    return fit;
  }
  fit.status = FitStatus::Ok;
  return fit;
}

}  // namespace cs2wall::aim
