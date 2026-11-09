#include "aim/AimCore.h"

#include <algorithm>
#include <cmath>

namespace cs2wall::aim {

const char* toString(AimState s) {
  switch (s) {
    case AimState::Disabled: return "Disabled";
    case AimState::Idle: return "Idle";
    case AimState::Acquire: return "Acquire";
    case AimState::Cooldown: return "Cooldown";
    case AimState::Track: return "Track";
  }
  return "?";
}

const char* toString(Blocker b) {
  switch (b) {
    case Blocker::None: return "active";
    case Blocker::NotEnabled: return "not enabled";
    case Blocker::Panicked: return "PANIC: stopped (enable again to re-arm)";
    case Blocker::GatesNotReady: return "a required gate is not ready";
    case Blocker::ProcessLost: return "game process / modules not available";
    case Blocker::GameNotFocused: return "game window not focused";
    case Blocker::MenuOpen: return "menu open";
    case Blocker::CursorVisible: return "OS cursor visible (not in the game world)";
    case Blocker::LocalDead: return "local player dead";
    case Blocker::Scoped: return "scoped (scoped aim is locked: scale unverified)";
    case Blocker::ViewDisagrees: return "view angles disagree with the local pawn";
    case Blocker::CameraInvalid: return "view matrix invalid or inconsistent";
    case Blocker::FrameStale: return "entity data stale";
    case Blocker::InputFailing: return "input failing or having no effect (release the key to retry)";
    case Blocker::KeyUp: return "waiting for the activation key";
  }
  return "?";
}

Blocker firstBlocker(const Guards& g) {
  if (!g.enabled) return Blocker::NotEnabled;
  if (g.panicked) return Blocker::Panicked;
  if (!g.gatesReady) return Blocker::GatesNotReady;
  if (!g.processOk) return Blocker::ProcessLost;
  if (!g.gameFocused) return Blocker::GameNotFocused;
  if (!g.menuClosed) return Blocker::MenuOpen;
  if (!g.cursorOk) return Blocker::CursorVisible;
  if (!g.localAlive) return Blocker::LocalDead;
  if (!g.notScoped) return Blocker::Scoped;
  if (!g.viewAgrees) return Blocker::ViewDisagrees;
  if (!g.cameraOk) return Blocker::CameraInvalid;
  if (!g.frameFresh) return Blocker::FrameStale;
  if (!g.keyHeld) return Blocker::KeyUp;
  return Blocker::None;
}

void InflightLedger::add(double timeSeconds, Angles delta) {
  const std::size_t slot = (head_ + count_) % kCapacity;
  buf_[slot] = {timeSeconds, delta};
  if (count_ < kCapacity)
    ++count_;
  else
    head_ = (head_ + 1) % kCapacity;  // full: the oldest entry is overwritten
}

Angles InflightLedger::sum(double nowSeconds, double windowSeconds) {
  while (count_ > 0 && nowSeconds - buf_[head_].t >= windowSeconds) {
    head_ = (head_ + 1) % kCapacity;
    --count_;
  }
  Angles total{};
  for (std::size_t i = 0; i < count_; ++i) {
    const Entry& e = buf_[(head_ + i) % kCapacity];
    total.pitch += e.d.pitch;
    total.yaw += e.d.yaw;
  }
  return total;
}

Angles InflightLedger::sumAged(double nowSeconds, double minAgeSeconds, double maxAgeSeconds) {
  while (count_ > 0 && nowSeconds - buf_[head_].t > maxAgeSeconds) {
    head_ = (head_ + 1) % kCapacity;
    --count_;
  }
  Angles total{};
  for (std::size_t i = 0; i < count_; ++i) {
    const Entry& e = buf_[(head_ + i) % kCapacity];
    if (nowSeconds - e.t < minAgeSeconds) continue;
    total.pitch += e.d.pitch;
    total.yaw += e.d.yaw;
  }
  return total;
}

void AimCore::pushCamera(Angles camera) {
  const std::size_t slot = (cameraHead_ + cameraCount_) % kCameraHistory;
  camera_[slot] = {now_, camera};
  if (cameraCount_ < kCameraHistory)
    ++cameraCount_;
  else
    cameraHead_ = (cameraHead_ + 1) % kCameraHistory;
  while (cameraCount_ > 1 && now_ - camera_[cameraHead_].t > kStallWindowSeconds) {  // keep only the window
    cameraHead_ = (cameraHead_ + 1) % kCameraHistory;
    --cameraCount_;
  }
}

bool AimCore::inputHasNoEffect(Angles camera) {
  const double minAge = std::max(kStallMinAgeSeconds, 3.0 * static_cast<double>(cfg_.inputLatencyMs) * 0.001);
  const Angles old = sent_.sumAged(now_, minAge, kStallWindowSeconds);
  const float sentDeg = std::hypot(old.pitch, old.yaw);
  if (sentDeg < kStallSentDegrees || cameraCount_ == 0) return false;
  const Angles moved = deltaAngles(camera_[cameraHead_].a, camera);  // camera change over the window
  return std::hypot(moved.pitch, moved.yaw) < kStallEffectRatio * sentDeg;
}

void AimCore::setConfig(const AimConfig& cfg) {
  const bool modeChanged = cfg.mode != cfg_.mode;
  cfg_ = cfg;
  cfg_.clamp();
  humanizer_.setParams(paramsFromPreset(cfg_.activePreset()));
  if (modeChanged) release();
}

void AimCore::release() {
  if (state_ == AimState::Acquire || state_ == AimState::Cooldown || state_ == AimState::Track) ++stats_.releases;
  sender_.reset();
  humanizer_.reset();
  ledger_.clear();
  sent_.clear();
  cameraHead_ = cameraCount_ = 0;
  hadTarget_ = false;
  lostWhileHeld_ = false;
  switchEngagement_ = false;
  currentSlot_ = 0;
  offset_ = {};
  stats_.targetSlot = 0;
  stats_.inflightDeg = 0.0f;
}

void AimCore::tick(const TickInput& in) {
  ++stats_.ticks;
  if (!std::isfinite(in.dt) || in.dt <= 0.0f) return;
  const float dt = std::min(in.dt, kHumanizerMaxStepSeconds);
  now_ += dt;

  if (!in.guards.keyHeld) {  // releasing the key clears the failure latch and the retry counter
    failing_ = false;
    consecutiveFailures_ = 0;
  }
  Blocker blocker = firstBlocker(in.guards);
  if (blocker == Blocker::None && failing_) blocker = Blocker::InputFailing;
  blocker_ = blocker;

  if (blocker != Blocker::None) {
    release();
    state_ = (blocker == Blocker::NotEnabled || blocker == Blocker::Panicked || blocker == Blocker::GatesNotReady)
                 ? AimState::Disabled
                 : AimState::Idle;
    return;
  }

  // Every guard passed and the key is held.
  pushCamera(in.camera);
  if (inputHasNoEffect(in.camera)) {  // input is being sent but the camera is not following: stop sending
    failing_ = true;
    release();
    state_ = AimState::Idle;
    blocker_ = Blocker::InputFailing;
    return;
  }
  const AimPreset& preset = cfg_.activePreset();
  // Recoil compensation is deliberately not read from the preset: it is locked off (no verified
  // recoil model). Closed-loop aiming at a target that stays inside the cone already follows the
  // camera, punch included, because the error is measured against the camera direction.
  SelectorInput sel;
  sel.frame = in.frame;
  sel.eye = in.eye;
  sel.view = in.camera;
  sel.preset = &preset;
  sel.visibleOnly = preset.visibleOnly && in.visibleOnlyAllowed;
  sel.currentSlot = currentSlot_;
  sel.currentHitbox = currentHitbox_;
  const SelectionOutcome pick = selectTarget(sel);
  stats_.lastKind = pick.kind;

  if (!pick.target.valid) {
    if (hadTarget_) {  // the target died, left the cone or became ineligible
      humanizer_.reset();
      sender_.reset();
      ledger_.clear();
      hadTarget_ = false;
      currentSlot_ = 0;
      offset_ = {};
      lostWhileHeld_ = true;
      ++stats_.releases;
    }
    stats_.targetSlot = 0;
    state_ = AimState::Idle;
    return;
  }

  if (!hadTarget_ || pick.kind == SelectKind::Switched) {
    switchEngagement_ = lostWhileHeld_ || pick.kind == SelectKind::Switched;
    humanizer_.beginEngagement(switchEngagement_);
    offset_ = humanizer_.rollAimPointOffset();
    hadTarget_ = true;
    lostWhileHeld_ = false;
    ++stats_.engagements;
  }
  currentSlot_ = pick.target.slot;
  currentHitbox_ = pick.target.hitbox;
  stats_.targetSlot = pick.target.slot;
  stats_.hitbox = pick.target.hitbox;
  stats_.targetAngleDeg = pick.target.angleDegrees;

  Angles want;
  if (!calcAngles(in.eye, pick.target.point + offset_, want)) return;
  want = normalizeAngles(want);

  // Input already commanded but not yet visible: whole counts on their way (latency window) plus the
  // fractional counts still owed by the sender. Both count as done when measuring the remaining error.
  const Angles flying = ledger_.sum(now_, static_cast<double>(cfg_.inputLatencyMs) * 0.001);
  const Angles owed = sender_.pendingAngles(cfg_.mouseScale);
  const Angles inflight{flying.pitch + owed.pitch, flying.yaw + owed.yaw};
  stats_.inflightDeg = std::hypot(inflight.pitch, inflight.yaw);
  const Angles predicted = normalizeAngles({in.camera.pitch + inflight.pitch, in.camera.yaw + inflight.yaw});

  const Angles step = humanizer_.step(predicted, want, dt);
  state_ = humanizer_.phase() == MovePhase::Delay ? (switchEngagement_ ? AimState::Cooldown : AimState::Acquire)
                                                  : AimState::Track;
  if (step.pitch == 0.0f && step.yaw == 0.0f) return;

  const SendResult r = sender_.sendAngles(step, cfg_.mouseScale);
  if (r.status == SendStatus::Sent) {
    consecutiveFailures_ = 0;
    const Angles applied{static_cast<float>(r.y) * cfg_.mouseScale.pitchPerCountY,
                         static_cast<float>(r.x) * cfg_.mouseScale.yawPerCountX};
    ledger_.add(now_, applied);
    sent_.add(now_, applied);
  } else if (r.status == SendStatus::SinkFailed || r.status == SendStatus::BadInput) {
    if (++consecutiveFailures_ >= kMaxConsecutiveSendFailures) failing_ = true;
  }
}

CoreStats AimCore::stats() const {
  CoreStats s = stats_;
  s.state = state_;
  s.blocker = blocker_;
  s.humanizer = humanizer_.stats();
  s.input = sender_.stats();
  return s;
}

}  // namespace cs2wall::aim
