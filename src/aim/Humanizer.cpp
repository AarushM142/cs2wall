#include "aim/Humanizer.h"

#include <algorithm>
#include <cmath>

namespace cs2wall::aim {

namespace {
constexpr float kTwoPi = 6.28318530717958647692f;

std::uint64_t splitmix64(std::uint64_t x) {
  x += 0x9E3779B97F4A7C15ull;
  x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
  x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
  return x ^ (x >> 31);
}

float minJerk(float u) {
  u = std::clamp(u, 0.0f, 1.0f);
  return u * u * u * (10.0f + u * (-15.0f + 6.0f * u));
}

float magnitude(Angles a) { return std::hypot(a.pitch, a.yaw); }

bool finiteAngles(Angles a) { return std::isfinite(a.pitch) && std::isfinite(a.yaw); }
}  // namespace

HumanizerParams paramsFromPreset(const AimPreset& p) {
  HumanizerParams h;
  h.minDurationMs = p.minDurationMs;
  h.maxSpeedDegPerSec = p.maxSpeedDegPerSec;
  h.trackingTauMs = p.trackingTauMs;
  h.reactionMinMs = p.reactionMinMs;
  h.reactionMaxMs = p.reactionMaxMs;
  h.switchDelayMinMs = p.switchDelayMinMs;
  h.switchDelayMaxMs = p.switchDelayMaxMs;
  h.overshootChance = p.overshootChance;
  h.overshootDegrees = p.overshootDegrees;
  h.tremorDegrees = p.tremorDegrees;
  h.aimPointOffsetUnits = p.aimPointOffsetUnits;
  h.durationJitter = kDefaultDurationJitter;
  return h;
}

const char* toString(MovePhase p) {
  switch (p) {
    case MovePhase::Idle: return "Idle";
    case MovePhase::Delay: return "Delay";
    case MovePhase::Move: return "Move";
    case MovePhase::Correct: return "Correct";
    case MovePhase::Track: return "Track";
  }
  return "?";
}

Humanizer::Humanizer(std::uint64_t seed) : rng_(splitmix64(seed)) {}

float Humanizer::uniform01() {
  // 53 random bits -> [0, 1). Built by hand because std::uniform_real_distribution is not
  // reproducible across standard libraries.
  return static_cast<float>(static_cast<double>(rng_() >> 11) * (1.0 / 9007199254740992.0));
}

void Humanizer::reset() {
  phase_ = MovePhase::Idle;
  delayRemaining_ = 0.0f;
  segDuration_ = 0.0f;
  segElapsed_ = 0.0f;
  overshoot_ = {};
  overshootActive_ = false;
  tremorTime_ = 0.0f;
}

void Humanizer::beginEngagement(bool targetSwitch) {
  reset();
  const float lo = targetSwitch ? params_.switchDelayMinMs : params_.reactionMinMs;
  const float hi = targetSwitch ? params_.switchDelayMaxMs : params_.reactionMaxMs;
  const float delayMs = (hi > lo) ? uniform(lo, hi) : std::max(lo, 0.0f);
  delayRemaining_ = std::max(delayMs, 0.0f) * 0.001f;
  for (int i = 0; i < 2; ++i) {  // physiological tremor sits around 8-12 Hz; two components per axis
    tremorFreq1_[i] = uniform(7.5f, 10.5f);
    tremorFreq2_[i] = uniform(10.5f, 13.5f);
    tremorPhase1_[i] = uniform(0.0f, kTwoPi);
    tremorPhase2_[i] = uniform(0.0f, kTwoPi);
  }
  phase_ = MovePhase::Delay;
  stats_.lastDelayMs = delayMs;
  stats_.peakSpeedDegPerSec = 0.0f;
  stats_.errorDeg = 0.0f;
  stats_.lastStepDeg = 0.0f;
  ++stats_.engagements;
  if (targetSwitch) ++stats_.switches;
}

glm::vec3 Humanizer::rollAimPointOffset() {
  const float radius = params_.aimPointOffsetUnits;
  if (!(radius > 0.0f)) return {};
  for (int i = 0; i < 32; ++i) {  // rejection sampling: uniform inside the unit sphere
    const glm::vec3 v{uniform(-1.0f, 1.0f), uniform(-1.0f, 1.0f), uniform(-1.0f, 1.0f)};
    if (glm::dot(v, v) <= 1.0f) return v * radius;
  }
  return {};
}

float Humanizer::segmentDuration(float distanceDeg, float minDurationMs) {
  float t = std::max(minDurationMs, 0.0f) * 0.001f;
  if (params_.maxSpeedDegPerSec > 0.0f) t = std::max(t, kMinJerkPeakFactor * distanceDeg / params_.maxSpeedDegPerSec);
  if (t > 0.0f && params_.durationJitter > 0.0f) t *= 1.0f + params_.durationJitter * uniform01();  // only longer
  return t;
}

void Humanizer::beginMove(Angles view, Angles target) {
  const Angles e = deltaAngles(view, target);
  const float dist = magnitude(e);
  segDuration_ = segmentDuration(dist, params_.minDurationMs);
  segElapsed_ = 0.0f;
  overshoot_ = {};
  overshootActive_ = false;
  if (segDuration_ > 0.0f && dist > kMinOvershootMoveDegrees && params_.overshootDegrees > 0.0f &&
      uniform01() < params_.overshootChance) {
    const float size = params_.overshootDegrees * (0.5f + 0.5f * uniform01());
    overshoot_ = {e.pitch / dist * size, e.yaw / dist * size};  // continue along the direction of travel
    overshootActive_ = true;
    ++stats_.overshoots;
  }
  phase_ = MovePhase::Move;
  ++stats_.moves;
}

Angles Humanizer::tremor() const {
  const float a = params_.tremorDegrees;
  if (!(a > 0.0f)) return {};
  auto axis = [&](int i) {
    return a * (0.6f * std::sin(kTwoPi * tremorFreq1_[i] * tremorTime_ + tremorPhase1_[i]) +
                0.4f * std::sin(kTwoPi * tremorFreq2_[i] * tremorTime_ + tremorPhase2_[i]));
  };
  return {axis(0), axis(1)};
}

Angles Humanizer::step(Angles view, Angles target, float dtSeconds) {
  if (!finiteAngles(view) || !finiteAngles(target) || !std::isfinite(dtSeconds) || dtSeconds <= 0.0f) return {};
  const float dt = std::min(dtSeconds, kHumanizerMaxStepSeconds);

  if (phase_ == MovePhase::Idle) return {};
  if (phase_ == MovePhase::Delay) {
    delayRemaining_ -= dt;
    if (delayRemaining_ > 0.0f) return {};
    beginMove(view, target);
  }

  // A tracking error far beyond what following can explain (target jumped, user turned away fast):
  // plan a fresh move instead of crawling. Skipped in instant mode, which snaps every tick anyway.
  if (phase_ == MovePhase::Track && !params_.instant() &&
      magnitude(deltaAngles(view, target)) > kReplanErrorDegrees)
    beginMove(view, target);

  tremorTime_ += dt;
  const Angles jitter = tremor();
  Angles goal{target.pitch + jitter.pitch, target.yaw + jitter.yaw};
  if (phase_ == MovePhase::Move && overshootActive_) {
    goal.pitch += overshoot_.pitch;
    goal.yaw += overshoot_.yaw;
  }
  const Angles e = deltaAngles(view, goal);

  float fraction = 1.0f;
  bool segmentDone = false;
  if (phase_ == MovePhase::Move || phase_ == MovePhase::Correct) {
    segElapsed_ += dt;
    if (segDuration_ <= 0.0f || segElapsed_ >= segDuration_) {
      segmentDone = true;  // fraction stays 1: close the remaining error
    } else {
      const float s0 = minJerk((segElapsed_ - dt) / segDuration_);
      const float s1 = minJerk(segElapsed_ / segDuration_);
      const float remaining = 1.0f - s0;
      fraction = remaining > 1e-6f ? (s1 - s0) / remaining : 1.0f;
    }
  } else {  // Track
    const float tau = params_.trackingTauMs * 0.001f;
    fraction = tau > 0.0f ? 1.0f - std::exp(-dt / tau) : 1.0f;
  }

  Angles out{e.pitch * fraction, e.yaw * fraction};
  float mag = magnitude(out);
  if (params_.maxSpeedDegPerSec > 0.0f && mag > 0.0f) {
    const float cap = params_.maxSpeedDegPerSec * dt;
    if (mag > cap) {
      const float k = cap / mag;
      out.pitch *= k;
      out.yaw *= k;
      mag = cap;
    }
  }

  stats_.errorDeg = magnitude(e);
  stats_.lastStepDeg = mag;
  stats_.peakSpeedDegPerSec = std::max(stats_.peakSpeedDegPerSec, mag / dt);

  if (segmentDone) {
    if (phase_ == MovePhase::Move && overshootActive_) {
      // Went past the target on purpose: now a shorter move back to the real target.
      overshootActive_ = false;
      overshoot_ = {};
      const Angles after{view.pitch + out.pitch, view.yaw + out.yaw};
      segDuration_ = segmentDuration(magnitude(deltaAngles(after, target)), params_.minDurationMs * 0.5f);
      segElapsed_ = 0.0f;
      phase_ = MovePhase::Correct;
    } else {
      phase_ = MovePhase::Track;
    }
  }
  return out;
}

HumanizerStats Humanizer::stats() const {
  HumanizerStats s = stats_;
  s.phase = phase_;
  return s;
}

}  // namespace cs2wall::aim
