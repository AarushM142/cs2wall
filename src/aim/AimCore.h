#pragma once
#include <array>
#include <cstddef>
#include <cstdint>

#include <glm/glm.hpp>

#include "aim/AimConfig.h"
#include "aim/AimMath.h"
#include "aim/Humanizer.h"
#include "aim/InputSender.h"
#include "aim/TargetSelector.h"
#include "core/Entity.h"

// The per-tick decision logic of the aim module, free of any game access: the controller thread
// measures the world and fills TickInput, the core decides and (through the InputSender it was
// given) produces mouse movement. With a fake sink the whole loop - latency and all - is tested
// against a simulated game without CS2 or a real mouse.
//
// Safety contract: input is produced only on a tick where EVERY guard is true. On the first tick
// where one is not (key released, focus lost, menu opened, local player dead, ...), all aim state
// is dropped: the sender's fractional remainder, the humanizer's engagement, the in-flight ledger,
// the target. The sender holds no button or key state, so nothing else can be left pressed.
namespace cs2wall::aim {

enum class AimState {
  Disabled,  // not enabled, panicked, or a gate is not ready
  Idle,      // waiting for the activation key or for a target
  Acquire,   // reaction delay before the first movement
  Cooldown,  // forced pause after the previous target was lost or replaced
  Track,     // moving to / following the target
};
const char* toString(AimState s);

// Why aim is not acting on this tick. Reported in the Aim tab so a dead module is never silent.
enum class Blocker {
  None,
  NotEnabled,
  Panicked,
  GatesNotReady,
  ProcessLost,
  GameNotFocused,
  MenuOpen,
  CursorVisible,
  LocalDead,
  Scoped,
  ViewDisagrees,
  CameraInvalid,
  FrameStale,
  InputFailing,
  KeyUp,  // everything else is fine: waiting for the activation key (normal idle)
};
const char* toString(Blocker b);

struct Guards {
  bool enabled = false;
  bool panicked = false;
  bool gatesReady = false;  // offsets present, build matches, mouse scale and latency calibrated
  bool processOk = false;
  bool gameFocused = false;
  bool menuClosed = false;
  bool cursorOk = false;    // OS cursor hidden, or the guard is switched off
  bool localAlive = false;
  bool notScoped = false;
  bool viewAgrees = false;  // dwViewAngles follows the local pawn's own view angle
  bool cameraOk = false;    // view matrix valid and consistent with the view angles
  bool frameFresh = false;  // the entity frame is recent and attached
  bool keyHeld = false;
};

// First failing guard in a fixed order; Blocker::None when all pass.
Blocker firstBlocker(const Guards& g);

// Recent input that the game has probably not applied yet. The control loop adds it to the measured
// camera angles so a correction is not sent twice while the first copy is still on its way.
class InflightLedger {
 public:
  void add(double timeSeconds, Angles delta);
  // Sum of entries younger than windowSeconds; older entries are dropped.
  Angles sum(double nowSeconds, double windowSeconds);
  // Sum of entries whose age is in [minAgeSeconds, maxAgeSeconds]; entries older than maxAge are dropped.
  Angles sumAged(double nowSeconds, double minAgeSeconds, double maxAgeSeconds);
  void clear() { head_ = count_ = 0; }
  std::size_t size() const { return count_; }

 private:
  struct Entry {
    double t = 0.0;
    Angles d{};
  };
  static constexpr std::size_t kCapacity = 256;
  std::array<Entry, kCapacity> buf_{};
  std::size_t head_ = 0;   // index of the oldest entry
  std::size_t count_ = 0;
};

struct TickInput {
  float dt = 0.0f;          // seconds since the previous tick
  Guards guards;
  Angles camera{};          // measured crosshair direction (view matrix), degrees
  glm::vec3 eye{};          // local eye position, world space
  const Frame* frame = nullptr;
  bool visibleOnlyAllowed = false;  // the visibility gate is open (verified); see Offsets::aimGates
};

struct CoreStats {
  AimState state = AimState::Disabled;
  Blocker blocker = Blocker::NotEnabled;
  SelectKind lastKind = SelectKind::None;
  int targetSlot = 0;
  Hitbox hitbox = Hitbox::Chest;
  float targetAngleDeg = 0.0f;  // crosshair to the aim joint
  float inflightDeg = 0.0f;     // magnitude of the input counted as still in flight
  std::uint64_t ticks = 0;
  std::uint64_t engagements = 0;
  std::uint64_t releases = 0;   // times an active engagement was dropped by a guard or a lost target
  HumanizerStats humanizer;
  InputStats input;
};

class AimCore {
 public:
  static constexpr int kMaxConsecutiveSendFailures = 10;
  // Stall watchdog: input that should have shown up in the camera by now but did not (game paused,
  // input blocked, the user fighting the mouse) latches input off until the key is released.
  // Looks at sends between max(kStallMinAgeSeconds, 3 x latency) and kStallWindowSeconds old.
  static constexpr double kStallWindowSeconds = 0.5;
  static constexpr double kStallMinAgeSeconds = 0.1;
  static constexpr float kStallSentDegrees = 6.0f;   // at least this much old input ...
  static constexpr float kStallEffectRatio = 0.1f;   // ... with less than this fraction of it visible

  AimCore(InputSender& sender, std::uint64_t seed) : sender_(sender), humanizer_(seed) {}

  // Takes effect on the next tick. Changing the mode drops the current engagement.
  void setConfig(const AimConfig& cfg);
  void tick(const TickInput& in);
  void stop() { release(); }  // drop everything now (panic, shutdown)

  CoreStats stats() const;

 private:
  struct CameraSample {
    double t = 0.0;
    Angles a{};
  };
  static constexpr std::size_t kCameraHistory = 256;

  void release();
  void pushCamera(Angles camera);
  bool inputHasNoEffect(Angles camera);

  InputSender& sender_;
  Humanizer humanizer_;
  InflightLedger ledger_;  // short window: input still on its way (latency)
  InflightLedger sent_;    // long window: input for the stall watchdog
  std::array<CameraSample, kCameraHistory> camera_{};
  std::size_t cameraHead_ = 0;
  std::size_t cameraCount_ = 0;
  AimConfig cfg_;
  double now_ = 0.0;
  AimState state_ = AimState::Disabled;
  Blocker blocker_ = Blocker::NotEnabled;
  bool hadTarget_ = false;
  bool lostWhileHeld_ = false;   // the next engagement is a switch, not a first reaction
  bool switchEngagement_ = false;
  std::uint8_t currentSlot_ = 0;
  Hitbox currentHitbox_ = Hitbox::Chest;
  glm::vec3 offset_{};
  int consecutiveFailures_ = 0;
  bool failing_ = false;
  CoreStats stats_;
};

}  // namespace cs2wall::aim
