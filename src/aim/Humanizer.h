#pragma once
#include <array>
#include <cstdint>
#include <random>

#include <glm/glm.hpp>

#include "aim/AimConfig.h"
#include "aim/AimMath.h"

// Behavioural humanization of the view movement. Pure and seedable: no clock, no Win32, no game
// access. The caller passes the time step, so the same seed and the same inputs always give the
// same output and everything here is unit-tested without the game.
//
// What it produces is a view-angle STEP (degrees) per tick. Turning that into mouse counts is
// InputSender's job and uses the calibrated MouseScale.
//
// Shape of one engagement:
//   beginEngagement()  -> Delay   seeded reaction delay (or the longer-lived switch delay)
//   first step         -> Move    minimum-jerk move toward the (possibly overshot) goal, capped in speed
//   move finished      -> Correct only when an overshoot was rolled: a shorter move back to the target
//                      -> Track   exponential follow of a moving target, still speed-capped
// Micro-jitter (tremor) is added to the goal in every phase after Delay.
//
// The move is a feedback form of the minimum-jerk profile: each tick covers the fraction
//   (s(t1) - s(t0)) / (1 - s(t0))   of the REMAINING error,   s(u) = 10u^3 - 15u^4 + 6u^5,
// measured from the real current view. For a static target and exact input this reproduces the
// textbook profile; for a moving target or user mouse movement it stays on course instead of
// replaying a stale plan.
namespace cs2wall::aim {

constexpr float kMinJerkPeakFactor = 1.875f;      // peak speed of the profile = 1.875 x (distance / duration)
constexpr float kDefaultDurationJitter = 0.10f;   // moves last up to 10% longer than the minimum
constexpr float kHumanizerMaxStepSeconds = 0.05f; // a longer gap between ticks is treated as a stall
constexpr float kReplanErrorDegrees = 8.0f;       // tracking error that triggers a fresh move
constexpr float kMinOvershootMoveDegrees = 1.0f;  // shorter moves never overshoot

struct HumanizerParams {
  float minDurationMs = 0.0f;
  float maxSpeedDegPerSec = 0.0f;  // 0 = unlimited
  float trackingTauMs = 0.0f;
  float reactionMinMs = 0.0f;
  float reactionMaxMs = 0.0f;
  float switchDelayMinMs = 0.0f;
  float switchDelayMaxMs = 0.0f;
  float overshootChance = 0.0f;
  float overshootDegrees = 0.0f;
  float tremorDegrees = 0.0f;
  float aimPointOffsetUnits = 0.0f;
  float durationJitter = 0.0f;  // each move lasts up to this fraction longer (never shorter)

  bool instant() const { return minDurationMs <= 0.0f && maxSpeedDegPerSec <= 0.0f; }
};

// Uses kDefaultDurationJitter for the jitter (not a user setting).
HumanizerParams paramsFromPreset(const AimPreset& preset);

enum class MovePhase { Idle, Delay, Move, Correct, Track };
const char* toString(MovePhase p);

struct HumanizerStats {
  MovePhase phase = MovePhase::Idle;
  float lastDelayMs = 0.0f;         // the delay rolled by the last beginEngagement()
  float errorDeg = 0.0f;            // remaining error before the last step
  float lastStepDeg = 0.0f;         // size of the last step
  float peakSpeedDegPerSec = 0.0f;  // fastest tick of the current engagement
  int engagements = 0;
  int switches = 0;                 // engagements started with targetSwitch = true
  int moves = 0;                    // Move segments planned
  int overshoots = 0;               // moves that rolled an overshoot
};

class Humanizer {
 public:
  explicit Humanizer(std::uint64_t seed = 1);

  void setParams(const HumanizerParams& p) { params_ = p; }
  const HumanizerParams& params() const { return params_; }

  // Back to Idle: no delay pending, no segment, no overshoot. The random stream continues.
  void reset();

  // Starts a new engagement: rolls the delay (switch range when targetSwitch) and the tremor phases.
  void beginEngagement(bool targetSwitch);

  // Random point inside a sphere of aimPointOffsetUnits around the joint (zero vector when 0).
  // Draw it once per target and add it to the aim point so the aim does not sit on the exact bone.
  glm::vec3 rollAimPointOffset();

  // View-angle change to apply this tick (degrees). Zero while Idle or in Delay, and for non-finite
  // input or dt <= 0. dt is clamped to kHumanizerMaxStepSeconds.
  Angles step(Angles view, Angles target, float dtSeconds);

  MovePhase phase() const { return phase_; }
  HumanizerStats stats() const;

 private:
  float uniform01();
  float uniform(float lo, float hi) { return lo + (hi - lo) * uniform01(); }
  float segmentDuration(float distanceDeg, float minDurationMs);
  void beginMove(Angles view, Angles target);
  Angles tremor() const;

  std::mt19937_64 rng_;
  HumanizerParams params_;
  MovePhase phase_ = MovePhase::Idle;
  float delayRemaining_ = 0.0f;  // seconds
  float segDuration_ = 0.0f;     // seconds, 0 = instant
  float segElapsed_ = 0.0f;
  Angles overshoot_{};
  bool overshootActive_ = false;
  float tremorTime_ = 0.0f;
  std::array<float, 2> tremorFreq1_{};
  std::array<float, 2> tremorFreq2_{};
  std::array<float, 2> tremorPhase1_{};
  std::array<float, 2> tremorPhase2_{};
  HumanizerStats stats_;
};

}  // namespace cs2wall::aim
