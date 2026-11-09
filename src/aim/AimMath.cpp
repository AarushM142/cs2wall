#include "aim/AimMath.h"

#include <cmath>

namespace cs2wall::aim {

namespace {
constexpr float kPi = 3.14159265358979323846f;
constexpr float kDegToRad = kPi / 180.0f;
constexpr float kRadToDeg = 180.0f / kPi;
constexpr float kAngleTolerance = 0.001f;
constexpr float kMinDistance = 1e-3f;

bool finite3(const glm::vec3& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }

int takeWhole(float& remainder) {
  float whole = std::trunc(remainder);
  constexpr float kMax = static_cast<float>(CountAccumulator::kMaxCountsPerCall);
  if (whole > kMax) whole = kMax;
  if (whole < -kMax) whole = -kMax;
  remainder -= whole;
  return static_cast<int>(whole);
}
}  // namespace

float normalizeYaw(float d) {
  if (!std::isfinite(d)) return d;
  d = std::fmod(d, 360.0f);  // (-360, 360)
  if (d > 180.0f)
    d -= 360.0f;
  else if (d <= -180.0f)
    d += 360.0f;
  return d;
}

bool validViewAngles(Angles a) {
  return std::isfinite(a.pitch) && std::isfinite(a.yaw) && std::fabs(a.pitch) <= kMaxPitch + kAngleTolerance &&
         std::fabs(a.yaw) <= 180.0f + kAngleTolerance;
}

Angles normalizeAngles(Angles a) {
  a.yaw = normalizeYaw(a.yaw);
  if (a.pitch > kMaxPitch) a.pitch = kMaxPitch;
  if (a.pitch < -kMaxPitch) a.pitch = -kMaxPitch;
  return a;
}

glm::vec3 angleToDirection(Angles a) {
  const float p = a.pitch * kDegToRad;
  const float y = a.yaw * kDegToRad;
  return {std::cos(p) * std::cos(y), std::cos(p) * std::sin(y), -std::sin(p)};
}

bool calcAngles(const glm::vec3& eye, const glm::vec3& target, Angles& out) {
  if (!finite3(eye) || !finite3(target)) return false;
  const glm::vec3 d = target - eye;
  const float horizontal = std::hypot(d.x, d.y);
  if (std::hypot(horizontal, d.z) < kMinDistance) return false;
  out.yaw = std::atan2(d.y, d.x) * kRadToDeg;
  out.pitch = std::atan2(-d.z, horizontal) * kRadToDeg;  // target above the eye => negative pitch
  return true;
}

Angles deltaAngles(Angles from, Angles to) { return {to.pitch - from.pitch, normalizeYaw(to.yaw - from.yaw)}; }

float angularDistance(Angles a, Angles b) {
  const glm::vec3 da = angleToDirection(a);
  const glm::vec3 db = angleToDirection(b);
  // atan2(|cross|, dot) stays accurate for tiny angles where acos(dot) loses precision.
  return std::atan2(glm::length(glm::cross(da, db)), glm::dot(da, db)) * kRadToDeg;
}

bool angleToTarget(Angles view, const glm::vec3& eye, const glm::vec3& target, float& degrees) {
  Angles toTarget;
  if (!std::isfinite(view.pitch) || !std::isfinite(view.yaw) || !calcAngles(eye, target, toTarget)) return false;
  degrees = angularDistance(view, toTarget);
  return std::isfinite(degrees);
}

bool inFov(Angles view, const glm::vec3& eye, const glm::vec3& target, float fovHalfAngleDegrees) {
  float deg = 0.0f;
  return angleToTarget(view, eye, target, deg) && deg <= fovHalfAngleDegrees;
}

bool cameraAnglesFromMatrix(const float (&m)[16], Angles& out) {
  const glm::vec3 f(m[12], m[13], m[14]);
  if (!finite3(f)) return false;
  const float len = glm::length(f);
  if (!(len > 0.98f && len < 1.02f)) return false;
  const glm::vec3 n = f / len;
  out.pitch = std::atan2(-n.z, std::hypot(n.x, n.y)) * kRadToDeg;
  out.yaw = std::atan2(n.y, n.x) * kRadToDeg;
  return true;
}

bool fovCircleRadiusPixels(const float (&m)[16], float screenWidthPixels, float fovDegrees, float& radiusPixels) {
  if (!std::isfinite(screenWidthPixels) || screenWidthPixels <= 0.0f || !std::isfinite(fovDegrees) || fovDegrees <= 0.0f ||
      fovDegrees >= 85.0f)
    return false;
  const float focal = glm::length(glm::vec3(m[0], m[1], m[2]));
  if (!std::isfinite(focal) || focal <= 0.0f) return false;
  radiusPixels = 0.5f * screenWidthPixels * focal * std::tan(fovDegrees * kDegToRad);
  return std::isfinite(radiusPixels);
}

bool MouseScale::valid() const {
  return std::isfinite(yawPerCountX) && std::isfinite(pitchPerCountY) && yawPerCountX != 0.0f && pitchPerCountY != 0.0f;
}

bool anglesToCounts(Angles delta, MouseScale scale, float& dx, float& dy) {
  if (!scale.valid() || !std::isfinite(delta.pitch) || !std::isfinite(delta.yaw)) return false;
  dx = delta.yaw / scale.yawPerCountX;
  dy = delta.pitch / scale.pitchPerCountY;
  return std::isfinite(dx) && std::isfinite(dy);
}

void CountAccumulator::add(float dx, float dy, int& wholeX, int& wholeY) {
  if (std::isfinite(dx)) remainderX += dx;
  if (std::isfinite(dy)) remainderY += dy;
  wholeX = takeWhole(remainderX);
  wholeY = takeWhole(remainderY);
}

}  // namespace cs2wall::aim
