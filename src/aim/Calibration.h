#pragma once
#include <vector>

#include "aim/AimMath.h"

// Pure math for the mouse-scale calibration. The measuring itself (send counts, read the view
// angles back) lives in AimController; this file only turns measurements into a MouseScale and
// says whether to believe it.
//
// One sample = "I sent `counts` mouse counts on one axis and the view changed by `degrees`".
// Both are SIGNED, so the fit recovers the sign convention instead of assuming it.
namespace cs2wall::aim {

struct CalibrationSample {
  float counts = 0.0f;   // counts sent on the axis, signed
  float degrees = 0.0f;  // resulting change of that angle, signed (yaw wrapped with deltaAngles)
};

constexpr int kMinCalibrationSamples = 6;
constexpr float kMaxScaleResidual = 0.05f;  // every sample within 5% of the fitted line

enum class FitStatus {
  Ok,
  TooFewSamples,
  BadSample,       // non-finite value or a zero-count sample
  NoMovement,      // the view did not respond: input not accepted, game not focused, wrong window...
  SignMismatch,    // some samples moved the view the opposite way: user moved the mouse, or noise
  Nonlinear,       // sample ratios disagree: pointer acceleration, or a clamped angle
  Implausible,     // fitted degrees/count is outside the believable range
};
const char* toString(FitStatus s);

struct ScaleFit {
  FitStatus status = FitStatus::TooFewSamples;
  float degreesPerCount = 0.0f;  // signed; only meaningful when status == Ok
  float maxRelativeResidual = 0.0f;
  int samples = 0;
  bool ok() const { return status == FitStatus::Ok; }
};

// Least squares through the origin: k = sum(c*d) / sum(c*c), then validates the fit.
ScaleFit fitScale(const std::vector<CalibrationSample>& samples);

}  // namespace cs2wall::aim
