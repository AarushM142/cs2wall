#pragma once
#include <array>
#include <cstdint>

#include "aim/AimMath.h"
#include "core/Entity.h"

// Aim settings. Pure data plus clamping: no Win32, no JSON (persistence lives in config/Config.cpp).
//
// Every number below is a USER TUNING value, not game data. Nothing here is a measured property of
// CS2 except the calibrated MouseScale, which stays zero ("uncalibrated") until a calibration run
// produces it. Defaults are starting points and are labelled uncalibrated in the UI.
namespace cs2wall::aim {

// Windows virtual-key codes, repeated here so this header stays free of <windows.h>.
constexpr int kVkXButton1 = 0x05;  // mouse side button 1
constexpr int kVkEnd = 0x23;
constexpr int kVkF8 = 0x77;

enum class AimMode : int { Soft = 0, Blatant = 1 };

// Aim points are skeleton joints (bone positions), in the order Joint declares them. The hitbox SIZE
// around a joint is not loaded from the game, which is why the aim-point offset is a plain radius
// in world units chosen by the user.
enum class Hitbox : int { Head = 0, Neck, Chest, Spine, Pelvis, Count };
constexpr int kHitboxCount = static_cast<int>(Hitbox::Count);

const char* toString(AimMode m);
const char* toString(Hitbox h);
bool hitboxFromString(const char* name, Hitbox& out);
Joint jointFor(Hitbox h);

struct AimPreset {
  float fovDegrees = 0.0f;          // cone half-angle around the crosshair
  float maxSpeedDegPerSec = 0.0f;   // peak view speed; 0 = unlimited
  float minDurationMs = 0.0f;       // shortest time for one move; 0 with unlimited speed = instant snap
  float trackingTauMs = 0.0f;       // lag while following a moving target after the move; 0 = locked
  float reactionMinMs = 0.0f;       // delay between "key held and target in FOV" and the first movement
  float reactionMaxMs = 0.0f;
  float switchDelayMinMs = 0.0f;    // forced pause when the target changes
  float switchDelayMaxMs = 0.0f;
  float overshootChance = 0.0f;     // 0..1 probability per move of going past the target first
  float overshootDegrees = 0.0f;    // size of that overshoot
  float tremorDegrees = 0.0f;       // amplitude of the micro-jitter around the aim point
  float aimPointOffsetUnits = 0.0f; // random aim-point offset radius around the joint, world units
  float switchHysteresisDegrees = 0.0f;  // a new target must be this much closer to replace the current one
  bool autoSwitch = false;          // allow changing target while the key stays held
  bool visibleOnly = false;         // requested; only effective when the visibility gate is open
  bool recoilCompensation = false;  // requested; locked off (no verified recoil model)
  std::array<Hitbox, kHitboxCount> hitboxPriority{Hitbox::Chest, Hitbox::Neck, Hitbox::Head, Hitbox::Spine,
                                                  Hitbox::Pelvis};
  std::array<bool, kHitboxCount> hitboxEnabled{true, true, true, false, false};  // indexed like hitboxPriority

  bool operator==(const AimPreset&) const = default;
};

AimPreset softPreset();     // humanized defaults
AimPreset blatantPreset();  // fast, wide defaults

struct AimConfig {
  bool enabled = false;  // master switch; the controller additionally requires every gate to be open
  AimMode mode = AimMode::Soft;
  int activationKey = kVkXButton1;
  int panicKey = kVkEnd;        // always stops aim and releases input; 0 = none
  int modeToggleKey = kVkF8;    // flips Soft <-> Blatant; 0 = none
  bool drawFovCircle = true;
  bool showDebugStats = true;
  std::uint64_t seed = 0;       // 0 = pick a random seed per run; non-zero = reproducible humanization
  AimPreset soft = softPreset();
  AimPreset blatant = blatantPreset();
  MouseScale mouseScale;        // measured by calibration; zeros = not calibrated
  // Measured by calibration: time from SendInput until the camera has turned. The controller treats
  // input younger than this as still in flight so it does not send the same correction twice.
  // 0 = not measured (aim stays disabled).
  float inputLatencyMs = 0.0f;
  // Aim only while the OS cursor is hidden (i.e. in the game world, not in a menu or the console).
  // Whether CS2 really hides the cursor in-game is UNVERIFIED; the Aim tab shows the live reading,
  // and this can be switched off if the guard never opens.
  bool requireHiddenCursor = true;

  const AimPreset& activePreset() const { return mode == AimMode::Soft ? soft : blatant; }
  void clamp();
  bool operator==(const AimConfig&) const = default;
};

// Makes `p` a permutation of all hitboxes: invalid or repeated entries are replaced by the missing
// ones (disabled) and at least one hitbox stays enabled.
void normalizeHitboxes(AimPreset& p);

// The calibrated scale is only believed inside this range of degrees per count.
constexpr float kMinPlausibleDegPerCount = 1e-4f;
constexpr float kMaxPlausibleDegPerCount = 5.0f;
bool plausibleMouseScale(MouseScale s);

constexpr float kMaxInputLatencyMs = 250.0f;

}  // namespace cs2wall::aim
