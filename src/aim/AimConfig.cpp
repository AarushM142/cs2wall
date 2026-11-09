#include "aim/AimConfig.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace cs2wall::aim {

namespace {

float cf(float v, float lo, float hi, float fallback) {
  return std::isfinite(v) ? std::clamp(v, lo, hi) : fallback;
}

bool validKey(int k) { return k >= 1 && k <= 0xFE; }

struct PresetLimits {
  float fovMax;
  bool allowUnlimitedSpeed;
  float speedMin;
  float speedMax;
  float durationMin;
  float durationMax;
};

constexpr PresetLimits kSoftLimits{15.0f, false, 10.0f, 2000.0f, 20.0f, 1000.0f};
constexpr PresetLimits kBlatantLimits{180.0f, true, 10.0f, 100000.0f, 0.0f, 1000.0f};

void clampPair(float& lo, float& hi, float maxMs, float defLo, float defHi) {
  lo = cf(lo, 0.0f, maxMs, defLo);
  hi = cf(hi, 0.0f, maxMs, defHi);
  if (hi < lo) std::swap(lo, hi);
}

void clampPreset(AimPreset& p, const AimPreset& def, const PresetLimits& lim) {
  p.fovDegrees = cf(p.fovDegrees, 0.5f, lim.fovMax, std::min(def.fovDegrees, lim.fovMax));
  if (lim.allowUnlimitedSpeed && std::isfinite(p.maxSpeedDegPerSec) && p.maxSpeedDegPerSec <= 0.0f)
    p.maxSpeedDegPerSec = 0.0f;
  else
    p.maxSpeedDegPerSec = cf(p.maxSpeedDegPerSec, lim.speedMin, lim.speedMax, def.maxSpeedDegPerSec);
  p.minDurationMs = cf(p.minDurationMs, lim.durationMin, lim.durationMax, def.minDurationMs);
  p.trackingTauMs = cf(p.trackingTauMs, 0.0f, 500.0f, def.trackingTauMs);
  clampPair(p.reactionMinMs, p.reactionMaxMs, 2000.0f, def.reactionMinMs, def.reactionMaxMs);
  clampPair(p.switchDelayMinMs, p.switchDelayMaxMs, 2000.0f, def.switchDelayMinMs, def.switchDelayMaxMs);
  p.overshootChance = cf(p.overshootChance, 0.0f, 1.0f, def.overshootChance);
  p.overshootDegrees = cf(p.overshootDegrees, 0.0f, 3.0f, def.overshootDegrees);
  p.tremorDegrees = cf(p.tremorDegrees, 0.0f, 0.5f, def.tremorDegrees);
  p.aimPointOffsetUnits = cf(p.aimPointOffsetUnits, 0.0f, 6.0f, def.aimPointOffsetUnits);
  p.switchHysteresisDegrees = cf(p.switchHysteresisDegrees, 0.0f, 20.0f, def.switchHysteresisDegrees);
  normalizeHitboxes(p);
}

}  // namespace

const char* toString(AimMode m) { return m == AimMode::Blatant ? "Blatant" : "Soft"; }

const char* toString(Hitbox h) {
  switch (h) {
    case Hitbox::Head: return "Head";
    case Hitbox::Neck: return "Neck";
    case Hitbox::Chest: return "Chest";
    case Hitbox::Spine: return "Spine";
    case Hitbox::Pelvis: return "Pelvis";
    default: return "?";
  }
}

bool hitboxFromString(const char* name, Hitbox& out) {
  if (!name) return false;
  for (int i = 0; i < kHitboxCount; ++i) {
    if (std::strcmp(name, toString(static_cast<Hitbox>(i))) == 0) {
      out = static_cast<Hitbox>(i);
      return true;
    }
  }
  return false;
}

Joint jointFor(Hitbox h) {
  switch (h) {
    case Hitbox::Head: return Joint::Head;
    case Hitbox::Neck: return Joint::Neck;
    case Hitbox::Chest: return Joint::Chest;
    case Hitbox::Spine: return Joint::Spine;
    case Hitbox::Pelvis: return Joint::Pelvis;
    default: return Joint::Chest;  // unreachable for valid input; callers validate hitbox values
  }
}

AimPreset softPreset() {
  AimPreset p;
  p.fovDegrees = 4.0f;
  p.maxSpeedDegPerSec = 160.0f;
  p.minDurationMs = 90.0f;
  p.trackingTauMs = 70.0f;
  p.reactionMinMs = 120.0f;
  p.reactionMaxMs = 250.0f;
  p.switchDelayMinMs = 150.0f;
  p.switchDelayMaxMs = 300.0f;
  p.overshootChance = 0.25f;
  p.overshootDegrees = 0.35f;
  p.tremorDegrees = 0.04f;
  p.aimPointOffsetUnits = 1.5f;
  p.switchHysteresisDegrees = 1.0f;
  p.autoSwitch = false;
  p.hitboxPriority = {Hitbox::Chest, Hitbox::Neck, Hitbox::Head, Hitbox::Spine, Hitbox::Pelvis};
  p.hitboxEnabled = {true, true, true, false, false};
  return p;
}

AimPreset blatantPreset() {
  AimPreset p;
  p.fovDegrees = 60.0f;
  p.maxSpeedDegPerSec = 0.0f;  // unlimited
  p.minDurationMs = 0.0f;      // instant
  p.trackingTauMs = 0.0f;
  p.switchHysteresisDegrees = 2.0f;
  p.autoSwitch = true;
  p.hitboxPriority = {Hitbox::Head, Hitbox::Neck, Hitbox::Chest, Hitbox::Spine, Hitbox::Pelvis};
  p.hitboxEnabled = {true, true, true, true, true};
  return p;
}

void normalizeHitboxes(AimPreset& p) {
  std::array<bool, kHitboxCount> used{};
  std::array<Hitbox, kHitboxCount> order{};
  std::array<bool, kHitboxCount> enabled{};
  int n = 0;
  for (int i = 0; i < kHitboxCount; ++i) {
    const int v = static_cast<int>(p.hitboxPriority[i]);
    if (v < 0 || v >= kHitboxCount || used[v]) continue;
    used[v] = true;
    order[n] = p.hitboxPriority[i];
    enabled[n] = p.hitboxEnabled[i];
    ++n;
  }
  for (int v = 0; v < kHitboxCount; ++v) {
    if (used[v]) continue;
    order[n] = static_cast<Hitbox>(v);
    enabled[n] = false;
    ++n;
  }
  if (std::none_of(enabled.begin(), enabled.end(), [](bool b) { return b; })) enabled[0] = true;
  p.hitboxPriority = order;
  p.hitboxEnabled = enabled;
}

bool plausibleMouseScale(MouseScale s) {
  return s.valid() && std::fabs(s.yawPerCountX) >= kMinPlausibleDegPerCount &&
         std::fabs(s.yawPerCountX) <= kMaxPlausibleDegPerCount &&
         std::fabs(s.pitchPerCountY) >= kMinPlausibleDegPerCount &&
         std::fabs(s.pitchPerCountY) <= kMaxPlausibleDegPerCount;
}

void AimConfig::clamp() {
  const AimConfig def;
  if (mode != AimMode::Soft && mode != AimMode::Blatant) mode = AimMode::Soft;
  if (!validKey(activationKey)) activationKey = def.activationKey;
  if (panicKey != 0 && !validKey(panicKey)) panicKey = def.panicKey;
  if (modeToggleKey != 0 && !validKey(modeToggleKey)) modeToggleKey = def.modeToggleKey;
  clampPreset(soft, def.soft, kSoftLimits);
  clampPreset(blatant, def.blatant, kBlatantLimits);
  if (!plausibleMouseScale(mouseScale)) mouseScale = MouseScale{};
  inputLatencyMs = cf(inputLatencyMs, 0.0f, kMaxInputLatencyMs, 0.0f);
}

}  // namespace cs2wall::aim
