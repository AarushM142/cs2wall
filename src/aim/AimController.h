#pragma once
#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#include <Windows.h>

#include "aim/AimConfig.h"
#include "aim/AimCore.h"
#include "aim/InputSender.h"
#include "core/EntityBuffer.h"
#include "cs2/Offsets.h"
#include "cs2/Process.h"

// The Win32 side of the aim module: one thread that attaches to cs2.exe with its OWN read-only
// handle (PROCESS_VM_READ, nothing is ever written to the game), measures the live state each tick,
// evaluates the guards, and hands the decision to AimCore. Also owns the hotkeys (panic, mode toggle)
// and the calibration run.
//
// Everything the module cannot yet know is reported, not guessed: the status carries one row per
// gate (offsets, build, scale, latency, ...) with a human-readable detail, and aim stays off while a
// required gate is closed.
namespace cs2wall::aim {

struct GateStatus {
  char name[44] = {};
  bool ok = false;
  bool required = false;  // aim cannot run while a required gate is closed
  char detail[220] = {};
};

enum class CalPhase { Idle, Countdown, Running, Succeeded, Failed };

struct CalibrationStatus {
  CalPhase phase = CalPhase::Idle;
  int countdownSeconds = 0;
  char message[300] = {};
};

// What the thread sees right now (for the Aim tab). Angles are degrees.
struct LiveReadout {
  bool valid = false;  // local state could be read and passed its plausibility checks
  float viewPitch = 0.0f, viewYaw = 0.0f;  // dwViewAngles
  float camPitch = 0.0f, camYaw = 0.0f;    // from the view matrix
  float cameraDeviationDeg = 0.0f;         // camera vs dwViewAngles (view punch shows up here)
  float viewVsPawnDeg = 0.0f;              // dwViewAngles vs the local pawn's own v_angle
  bool cursorHidden = false;
  bool gameFocused = false;
  bool alive = false;
  bool scoped = false;
  char whyInvalid[100] = {};
};

struct AimStatus {
  static constexpr int kMaxGates = 10;
  std::array<GateStatus, kMaxGates> gates{};
  int gateCount = 0;
  bool ready = false;     // every required gate is open
  bool visibleOnlyUnlocked = false;  // the visibility gate is open (verified by the user's mark)
  bool attached = false;
  bool panicked = false;
  LiveReadout live;
  CoreStats core;
  float tickHz = 0.0f;
  CalibrationStatus cal;
};

class AimController {
 public:
  AimController(const cs2::Offsets& offsets, EntityBuffer& buffer);
  ~AimController() { stop(); }
  AimController(const AimController&) = delete;
  AimController& operator=(const AimController&) = delete;

  void start();
  void stop();

  // --- UI thread ---
  void setConfig(const AimConfig& cfg);  // call every frame; cheap
  void setMenuOpen(bool open) { menuOpen_.store(open, std::memory_order_relaxed); }
  AimStatus status() const;

  // Starts a 5 second countdown, then measures mouse scale and input latency by injecting small
  // known movements and reading the view back. Needs the game focused, the menu closed, a living
  // local player and hands off the mouse.
  void requestCalibration() { calRequest_.store(1); }
  void cancelCalibration() { calRequest_.store(2); }

  // True once per event. The UI applies them to its config (panic disables aim; the toggle flips the mode).
  bool consumePanic() { return panicEvents_.exchange(0) > 0; }
  bool consumeModeToggle() { return modeToggleEvents_.exchange(0) > 0; }
  // True once after a successful calibration; the UI stores the values in its config.
  bool takeCalibration(MouseScale& scale, float& latencyMs);

 private:
  struct Live {
    bool ok = false;
    Angles view{}, pawnView{}, camera{};
    glm::vec3 eye{};
    std::int32_t health = 0;
    std::uint8_t life = 0;
    bool scoped = false;
    bool cameraOk = false;
    float cameraDeviation = 0.0f;
    float viewVsPawn = 0.0f;
  };
  struct AxisSample {
    float counts = 0.0f;
    float viewDelta = 0.0f;
    float camDelta = 0.0f;
    float latencyMs = -1.0f;
  };

  void run(std::stop_token st);
  bool attach();
  void detach();
  bool readLive(Live& out, const char*& why) const;
  bool readViewAndCamera(Angles& view, Angles& camera) const;
  void buildGates(const AimConfig& cfg, bool liveOk, AimStatus& out) const;
  bool calibrate(std::stop_token st, MouseScale& scale, float& latencyMs, std::string& why);
  bool measureAxis(std::stop_token st, bool yawAxis, int counts, AxisSample& out, std::string& why);
  bool calibrationPreconditions(std::string& why) const;
  bool gameFocused() const;
  void setCalibration(CalPhase phase, int countdown, const std::string& message);

  const cs2::Offsets& o_;
  EntityBuffer& buffer_;

  // Thread-confined state.
  cs2::Process proc_;
  cs2::ModuleInfo client_{};
  cs2::ModuleInfo engine_{};
  HWND game_ = nullptr;
  std::int32_t gameBuild_ = 0;
  std::string attachDetail_ = "cs2.exe not found";
  InputSender sender_;
  std::unique_ptr<AimCore> core_;
  std::unique_ptr<Frame> frame_;
  std::uint64_t frameSeq_ = 0;
  AimConfig activeCfg_;
  CalibrationStatus cal_;

  // Shared with the UI thread.
  mutable std::mutex mu_;
  AimConfig cfg_;
  AimStatus status_;
  MouseScale calScale_;
  float calLatencyMs_ = 0.0f;
  bool calReady_ = false;
  std::atomic<bool> menuOpen_{false};
  std::atomic<bool> panicked_{false};
  std::atomic<int> panicEvents_{0};
  std::atomic<int> modeToggleEvents_{0};
  std::atomic<int> calRequest_{0};  // 1 = start, 2 = cancel
  std::jthread thread_;
};

}  // namespace cs2wall::aim
