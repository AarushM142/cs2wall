#include "aim/AimController.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <random>
#include <utility>
#include <vector>

#include "aim/AimMath.h"
#include "aim/Calibration.h"
#include "core/FrameTiming.h"
#include "core/Log.h"
#include "math/WorldToScreen.h"

namespace cs2wall::aim {

namespace {
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

constexpr float kViewAgreeDegrees = 1.0f;            // dwViewAngles vs the pawn's own v_angle (same limit as --aim-probe)
constexpr float kMaxCameraDeviationDegrees = 30.0f;  // view punch is far below this; more means a stale or garbage matrix
constexpr auto kFrameMaxAge = 150ms;
constexpr float kMaxAbsCoord = 65536.0f;
constexpr int kAimTickHz = 250;
constexpr int kIdleTickHz = 50;
constexpr auto kCalibrationCountdown = 5s;
constexpr float kCalibrationMaxPitch = 45.0f;        // start near the horizon so the pitch clamp is never reached
constexpr float kCalibrationProbeCounts = 6.0f;
constexpr float kCalibrationDegrees[] = {1.0f, 2.0f, 4.0f};
constexpr float kMinDetectableDegrees = 0.004f;

std::string sfmt(const char* f, ...) {
  char buf[512];
  va_list ap;
  va_start(ap, f);
  std::vsnprintf(buf, sizeof(buf), f, ap);
  va_end(ap);
  return buf;
}

template <std::size_t N>
void setText(char (&dst)[N], const std::string& s) {
  std::snprintf(dst, N, "%s", s.c_str());
}

bool plausibleVec(const glm::vec3& v) {
  return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z) && std::fabs(v.x) < kMaxAbsCoord &&
         std::fabs(v.y) < kMaxAbsCoord && std::fabs(v.z) < kMaxAbsCoord;
}

bool keyDown(int vk) { return vk > 0 && (GetAsyncKeyState(vk) & 0x8000) != 0; }

bool cursorHidden(bool& known) {
  CURSORINFO ci{};
  ci.cbSize = sizeof(ci);
  known = GetCursorInfo(&ci) != 0;
  return known && (ci.flags & CURSOR_SHOWING) == 0;
}

std::uint64_t pickSeed(std::uint64_t configured) {
  if (configured != 0) return configured;
  std::random_device rd;
  return (static_cast<std::uint64_t>(rd()) << 32) ^ rd() ^ static_cast<std::uint64_t>(Clock::now().time_since_epoch().count());
}

double median(std::vector<float> v) {
  if (v.empty()) return 0.0;
  std::sort(v.begin(), v.end());
  const std::size_t n = v.size();
  return (n % 2) ? v[n / 2] : 0.5 * (v[n / 2 - 1] + v[n / 2]);
}
}  // namespace

AimController::AimController(const cs2::Offsets& offsets, EntityBuffer& buffer) : o_(offsets), buffer_(buffer) {}

void AimController::start() {
  if (thread_.joinable()) return;
  frame_ = std::make_unique<Frame>();
  {
    std::lock_guard lk(mu_);
    activeCfg_ = cfg_;
  }
  core_ = std::make_unique<AimCore>(sender_, pickSeed(activeCfg_.seed));
  core_->setConfig(activeCfg_);
  thread_ = std::jthread([this](std::stop_token st) { run(st); });
}

void AimController::stop() {
  if (thread_.joinable()) {
    thread_.request_stop();
    thread_.join();
  }
  if (core_) core_->stop();  // drops the fractional remainder; the sender holds no button state
  detach();
}

void AimController::setConfig(const AimConfig& cfg) {
  std::lock_guard lk(mu_);
  cfg_ = cfg;
}

AimStatus AimController::status() const {
  std::lock_guard lk(mu_);
  return status_;
}

bool AimController::takeCalibration(MouseScale& scale, float& latencyMs) {
  std::lock_guard lk(mu_);
  if (!calReady_) return false;
  calReady_ = false;
  scale = calScale_;
  latencyMs = calLatencyMs_;
  return true;
}

void AimController::setCalibration(CalPhase phase, int countdown, const std::string& message) {
  cal_.phase = phase;
  cal_.countdownSeconds = countdown;
  setText(cal_.message, message);
  std::lock_guard lk(mu_);
  status_.cal = cal_;
}

// ---------------------------------------------------------------- attach / reads

bool AimController::attach() {
  if (!proc_.attach(L"cs2.exe")) {
    attachDetail_ = "cs2.exe not running";
    return false;
  }
  if (!proc_.findModule(L"client.dll", client_) || !proc_.findModule(L"engine2.dll", engine_)) {
    attachDetail_ = "client.dll / engine2.dll not loaded yet";
    proc_.detach();
    return false;
  }
  std::int32_t build = 0;
  if (!engine_.contains(engine_.base + o_.engine2_dwBuildNumber, 4) ||
      !proc_.read(engine_.base + o_.engine2_dwBuildNumber, build)) {
    attachDetail_ = "cannot read the game build number";
    proc_.detach();
    return false;
  }
  gameBuild_ = build;
  if (build != o_.buildNumber) {
    // Deliberately stricter than the ESP reader: a wrong RVA here would feed garbage into mouse movement.
    attachDetail_ = sfmt("game build %d != offsets build %d: aim refuses to run (--ignore-build does not apply to aim)",
                         build, o_.buildNumber);
    proc_.detach();
    return false;
  }
  const bool inRange = client_.contains(client_.base + o_.client_dwLocalPlayerPawn, 8) &&
                       client_.contains(client_.base + o_.client_dwViewMatrix, 64) &&
                       (!o_.aim.client_dwViewAngles || client_.contains(client_.base + *o_.aim.client_dwViewAngles, 12));
  if (!inRange) {
    attachDetail_ = "an aim RVA falls outside client.dll";
    proc_.detach();
    return false;
  }
  attachDetail_ = sfmt("attached, game build %d matches the offsets", build);
  logf("aim: attached to cs2.exe pid=%lu build=%d", proc_.pid(), build);
  return true;
}

void AimController::detach() {
  proc_.detach();
  client_ = {};
  engine_ = {};
  game_ = nullptr;
}

bool AimController::gameFocused() const {
  return game_ && IsWindow(game_) && !IsIconic(game_) && GetForegroundWindow() == game_;
}

bool AimController::readViewAndCamera(Angles& view, Angles& camera) const {
  if (!o_.aim.client_dwViewAngles) return false;
  glm::vec3 va{};
  float raw[16] = {};
  if (!proc_.read(client_.base + *o_.aim.client_dwViewAngles, va) ||
      !proc_.read(client_.base + o_.client_dwViewMatrix, raw, sizeof(raw)))
    return false;
  view = {va.x, va.y};
  return validViewAngles(view) && math::validateMatrix(math::matrixFromRowMajor(raw)) == math::MatrixStatus::Ok &&
         cameraAnglesFromMatrix(raw, camera);
}

bool AimController::readLive(Live& L, const char*& why) const {
  L = {};
  if (!o_.aim.client_dwViewAngles || !o_.aim.pawn_v_angle || !o_.aim.pawn_m_bIsScoped) {
    why = "aim offsets missing";
    return false;
  }
  std::uint64_t pawn = 0;
  if (!proc_.read(client_.base + o_.client_dwLocalPlayerPawn, pawn) || !cs2::isUserPointer(pawn)) {
    why = "no local pawn (not in a match)";
    return false;
  }
  std::uint64_t scene = 0;
  std::uint8_t scoped = 0;
  if (!proc_.read(pawn + o_.C_BaseEntity_m_iHealth, L.health) || !proc_.read(pawn + o_.C_BaseEntity_m_lifeState, L.life) ||
      !proc_.read(pawn + o_.C_BaseEntity_m_pGameSceneNode, scene) || !cs2::isUserPointer(scene) ||
      !proc_.read(pawn + *o_.aim.pawn_m_bIsScoped, scoped)) {
    why = "local pawn fields unreadable";
    return false;
  }
  glm::vec3 origin{}, viewOffset{}, pawnAngles{};
  if (!proc_.read(scene + o_.CGameSceneNode_m_vecAbsOrigin, origin) || !plausibleVec(origin)) {
    why = "local origin unreadable";
    return false;
  }
  if (!proc_.read(pawn + o_.C_BaseModelEntity_m_vecViewOffset + o_.viewOffsetVec3OffsetInField, viewOffset) ||
      !plausibleVec(viewOffset) || !(viewOffset.z > 8.0f && viewOffset.z < 120.0f)) {
    why = "eye height unreadable";  // no guessed fallback: a wrong eye height would aim off by the difference
    return false;
  }
  L.eye = origin + viewOffset;
  if (!proc_.read(pawn + *o_.aim.pawn_v_angle, pawnAngles)) {
    why = "pawn v_angle unreadable";
    return false;
  }
  L.pawnView = {pawnAngles.x, pawnAngles.y};
  if (!readViewAndCamera(L.view, L.camera)) {
    why = "view angles or view matrix invalid";
    return false;
  }
  L.scoped = scoped != 0;
  L.cameraDeviation = angularDistance(L.camera, L.view);
  L.cameraOk = L.cameraDeviation <= kMaxCameraDeviationDegrees;
  L.viewVsPawn = validViewAngles(L.pawnView) ? angularDistance(L.view, L.pawnView) : 180.0f;
  L.ok = true;
  return true;
}

// ---------------------------------------------------------------- gates (for the Aim tab)

void AimController::buildGates(const AimConfig& cfg, bool liveOk, AimStatus& out) const {
  out.gateCount = 0;
  auto add = [&](const char* name, bool ok, bool required, const std::string& detail) {
    if (out.gateCount >= AimStatus::kMaxGates) return;
    GateStatus& g = out.gates[static_cast<std::size_t>(out.gateCount++)];
    g = {};
    setText(g.name, name);
    g.ok = ok;
    g.required = required;
    setText(g.detail, detail);
  };

  const auto missing = aimMissingRequired(o_);
  std::string missingText;
  for (const std::string& m : missing) missingText += (missingText.empty() ? "" : "; ") + m;
  if (missing.empty())
    add("Aim offsets", true, true,
        sfmt("dwViewAngles client+0x%llX, v_angle +0x%X, m_bIsScoped +0x%X (offsets for build %d)",
             static_cast<unsigned long long>(*o_.aim.client_dwViewAngles), *o_.aim.pawn_v_angle,
             *o_.aim.pawn_m_bIsScoped, o_.buildNumber));
  else
    add("Aim offsets", false, true, "UNKNOWN, module disabled: " + missingText);

  add("Game attached, build matches", proc_.isOpen(), true, attachDetail_);
  add("Local state readable", liveOk, true, liveOk ? "alive/eye/view angles/matrix read and plausible" : status_.live.whyInvalid);

  const bool scaleOk = plausibleMouseScale(cfg.mouseScale);
  add("Mouse scale calibrated", scaleOk, true,
      scaleOk ? sfmt("yaw %+.5f deg/count, pitch %+.5f deg/count (measured, signed)", cfg.mouseScale.yawPerCountX,
                     cfg.mouseScale.pitchPerCountY)
              : "UNKNOWN, module disabled: run the calibration");
  add("Input latency measured", cfg.inputLatencyMs > 0.0f, true,
      cfg.inputLatencyMs > 0.0f ? sfmt("%.1f ms from SendInput to the camera turning", cfg.inputLatencyMs)
                                : "UNKNOWN, module disabled: run the calibration");

  const bool visOk = aimSpottedTimingVerified(o_) && aimMissingForVisibleOnly(o_).empty();
  out.visibleOnlyUnlocked = visOk;
  add("Visible only", visOk, false,
      visOk ? sfmt("unlocked by your mark for build %d in cs2_layout.json", o_.aimSpottedTimingVerifiedBuild)
            : "LOCKED: spotted-bit timing unverified. Run --aim-probe 30, holding F9 only while an enemy is visible, "
              "then set aimGates.spottedTimingVerifiedBuild in offsets/cs2_layout.json");
  add("Recoil compensation", false, false,
      "LOCKED: no verified recoil decay model. Aiming at a target inside the cone already follows the camera, punch included");
  add("Scoped aim", false, false, "LOCKED: scoped counts-to-degrees scale unverified. Aim pauses while scoped");

  const LiveReadout& l = status_.live;
  add("Hidden-cursor guard", !cfg.requireHiddenCursor || l.cursorHidden, false,
      sfmt("OS cursor is %s now%s", l.cursorHidden ? "hidden" : "VISIBLE", cfg.requireHiddenCursor ? "" : " (guard switched off)"));

  out.ready = true;
  for (int i = 0; i < out.gateCount; ++i)
    if (out.gates[static_cast<std::size_t>(i)].required && !out.gates[static_cast<std::size_t>(i)].ok) out.ready = false;
}

// ---------------------------------------------------------------- calibration

bool AimController::calibrationPreconditions(std::string& why) const {
  if (!proc_.isOpen()) {
    why = "cs2.exe is not attached";
    return false;
  }
  if (!gameFocused()) {
    why = "the game window is not focused: click it during the countdown";
    return false;
  }
  if (menuOpen_.load(std::memory_order_relaxed)) {
    why = "the menu is open: press its key to close it during the countdown";
    return false;
  }
  Live L;
  const char* w = "";
  if (!readLive(L, w)) {
    why = std::string("local state not readable: ") + w;
    return false;
  }
  if (L.health <= 0 || L.life != 0) {
    why = "the local player is dead";
    return false;
  }
  if (L.scoped) {
    why = "scoped: unscope first";
    return false;
  }
  if (L.viewVsPawn > kViewAgreeDegrees) {
    why = "dwViewAngles does not follow the local pawn";
    return false;
  }
  if (!L.cameraOk) {
    why = "the view matrix disagrees with the view angles";
    return false;
  }
  if (std::fabs(L.view.pitch) > kCalibrationMaxPitch) {
    why = "look closer to the horizon (|pitch| must be at most 45 degrees)";
    return false;
  }
  if (activeCfg_.requireHiddenCursor) {
    bool known = false;
    if (!cursorHidden(known)) {
      why = "the OS cursor is visible (not in the game world). If CS2 never hides it, switch the hidden-cursor guard off in the Aim tab";
      return false;
    }
  }
  return true;
}

bool AimController::measureAxis(std::stop_token st, bool yawAxis, int counts, AxisSample& out, std::string& why) {
  Angles viewA{}, camA{}, viewB{}, camB{};
  if (!readViewAndCamera(viewA, camA)) {
    why = "view angles unreadable";
    return false;
  }
  Sleep(25);
  if (!readViewAndCamera(viewB, camB)) {
    why = "view angles unreadable";
    return false;
  }
  if (angularDistance(viewA, viewB) > 0.01f) {
    why = "the view is moving: take your hands off the mouse";
    return false;
  }
  const Angles view0 = viewB, cam0 = camB;

  const auto t0 = Clock::now();
  const SendResult r = yawAxis ? sender_.sendCounts(counts, 0) : sender_.sendCounts(0, counts);
  if (r.status != SendStatus::Sent) {
    why = sfmt("SendInput refused the event (GetLastError=%lu)", static_cast<unsigned long>(sender_.stats().lastError));
    return false;
  }

  FrameLimiter limiter;
  std::vector<std::pair<float, float>> series;  // (ms since send, camera delta on this axis)
  series.reserve(700);
  Angles lastView = view0, lastCam = cam0;
  auto lastChange = Clock::now();
  for (;;) {
    limiter.wait(1000);
    const auto now = Clock::now();
    const float ms = std::chrono::duration<float, std::milli>(now - t0).count();
    if (st.stop_requested() || !gameFocused() || !proc_.stillRunning() || keyDown(activeCfg_.panicKey)) {
      why = "aborted (panic key, focus lost, or the game closed)";
      return false;
    }
    Angles v{}, c{};
    if (!readViewAndCamera(v, c)) {
      why = "view angles became unreadable";
      return false;
    }
    const Angles dc = deltaAngles(cam0, c);
    series.emplace_back(ms, yawAxis ? dc.yaw : dc.pitch);
    if (angularDistance(v, lastView) > 0.002f) lastChange = now;
    lastView = v;
    lastCam = c;
    if (ms >= 120.0f && now - lastChange >= 60ms) break;
    if (ms > 700.0f) break;
  }

  const Angles dv = deltaAngles(view0, lastView);
  const Angles dc = deltaAngles(cam0, lastCam);
  out.counts = static_cast<float>(counts);
  out.viewDelta = yawAxis ? dv.yaw : dv.pitch;
  out.camDelta = yawAxis ? dc.yaw : dc.pitch;
  out.latencyMs = -1.0f;
  if (std::fabs(out.camDelta) >= 0.05f) {  // time until the camera has covered 90% of its final change
    for (const auto& s : series) {
      if (std::fabs(s.second) >= 0.9f * std::fabs(out.camDelta)) {
        out.latencyMs = s.first;
        break;
      }
    }
  }
  return true;
}

bool AimController::calibrate(std::stop_token st, MouseScale& scale, float& latencyMs, std::string& why) {
  if (!calibrationPreconditions(why)) return false;
  {
    Angles a{}, ca{}, b{}, cb{};
    if (!readViewAndCamera(a, ca)) {
      why = "view angles unreadable";
      return false;
    }
    for (int i = 0; i < 10; ++i) {
      Sleep(30);
      if (!readViewAndCamera(b, cb) || angularDistance(a, b) > 0.01f) {
        why = "the view is not stable: take your hands off the mouse and stand still";
        return false;
      }
    }
  }

  std::array<float, 2> perCount{};
  std::array<float, 2> residual{};
  std::vector<float> latencies;
  int cameraMismatches = 0, cameraSamples = 0;

  for (int axis = 0; axis < 2; ++axis) {  // 0 = X counts -> yaw, 1 = Y counts -> pitch
    const bool yawAxis = axis == 0;
    const char* axisName = yawAxis ? "yaw" : "pitch";
    std::vector<CalibrationSample> samples;
    std::vector<int> plan = {static_cast<int>(kCalibrationProbeCounts), -static_cast<int>(kCalibrationProbeCounts)};
    float rough = 0.0f;

    auto measure = [&](int counts) -> bool {
      setCalibration(CalPhase::Running, 0, sfmt("measuring %s: %+d counts", axisName, counts));
      AxisSample s;
      if (!measureAxis(st, yawAxis, counts, s, why)) return false;
      if (std::fabs(s.viewDelta) < kMinDetectableDegrees) {
        why = sfmt("the view did not respond to %+d injected %s counts: CS2 may not accept SendInput relative moves, "
                   "or the game window is not receiving input",
                   counts, axisName);
        return false;
      }
      samples.push_back({s.counts, s.viewDelta});
      if (std::fabs(s.viewDelta) >= 0.05f) {
        ++cameraSamples;
        const float ratio = s.camDelta / s.viewDelta;
        if (!(ratio > 0.85f && ratio < 1.15f)) ++cameraMismatches;
      }
      if (s.latencyMs > 0.0f) latencies.push_back(s.latencyMs);
      return true;
    };

    for (int counts : plan)
      if (!measure(counts)) return false;
    rough = std::fabs(samples[0].degrees / samples[0].counts);
    if (!(rough > 0.0f) || !std::isfinite(rough)) {
      why = "probe measurement unusable";
      return false;
    }
    for (float deg : kCalibrationDegrees) {
      const int n = std::clamp(static_cast<int>(std::lround(deg / rough)), 3, 500);
      if (!measure(n) || !measure(-n)) return false;
    }

    const ScaleFit fit = fitScale(samples);
    if (!fit.ok()) {
      why = sfmt("%s fit rejected: %s (worst residual %.1f%%, %d samples). Hands off the mouse; pointer acceleration "
                 "(Enhance pointer precision) must be off",
                 axisName, toString(fit.status), fit.maxRelativeResidual * 100.0f, fit.samples);
      return false;
    }
    perCount[static_cast<std::size_t>(axis)] = fit.degreesPerCount;
    residual[static_cast<std::size_t>(axis)] = fit.maxRelativeResidual;
  }

  if (cameraSamples == 0 || cameraMismatches > 1) {
    why = sfmt("the view-matrix camera disagrees with the view-angle change (%d of %d samples outside 15%%)",
               cameraMismatches, cameraSamples);
    return false;
  }
  if (latencies.size() < 4) {
    why = "latency could not be measured (the camera never moved by 0.05 degrees or more)";
    return false;
  }
  const MouseScale result{perCount[0], perCount[1]};
  if (!plausibleMouseScale(result)) {
    why = "the fitted scale is outside the plausible range";
    return false;
  }
  scale = result;
  latencyMs = std::clamp(static_cast<float>(median(latencies)), 1.0f, kMaxInputLatencyMs);
  sender_.reset();
  why = sfmt("OK: yaw %+.5f deg/count, pitch %+.5f deg/count, input latency %.1f ms; worst fit residual %.1f%% / %.1f%%. "
             "Applied to the config: Save to keep it.",
             scale.yawPerCountX, scale.pitchPerCountY, latencyMs, residual[0] * 100.0f, residual[1] * 100.0f);
  return true;
}

// ---------------------------------------------------------------- the thread

void AimController::run(std::stop_token st) {
  SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
  FrameLimiter limiter;
  auto lastTick = Clock::now();
  Clock::time_point lastPublish{}, lastAttach{}, lastWindow{}, calEnd{}, lastHz = lastTick;
  bool panicPrev = false, modePrev = false;
  int hzTicks = 0;
  float hz = 0.0f;
  AimConfig applied = activeCfg_;

  while (!st.stop_requested()) {
    {
      std::lock_guard lk(mu_);
      activeCfg_ = cfg_;
    }
    if (!(activeCfg_ == applied)) {
      core_->setConfig(activeCfg_);
      applied = activeCfg_;
    }
    const AimConfig& cfg = activeCfg_;

    const auto now = Clock::now();
    const float dt = std::chrono::duration<float>(now - lastTick).count();
    lastTick = now;
    ++hzTicks;
    if (now - lastHz >= 1s) {
      hz = static_cast<float>(hzTicks) / std::chrono::duration<float>(now - lastHz).count();
      hzTicks = 0;
      lastHz = now;
    }

    if (!proc_.isOpen() && now - lastAttach > 500ms) {
      lastAttach = now;
      attach();
    }
    if (proc_.isOpen() && !proc_.stillRunning()) {
      logf("aim: cs2.exe exited");
      attachDetail_ = "cs2.exe exited";
      detach();
      core_->stop();
    }
    if (proc_.isOpen() && (!game_ || now - lastWindow > 1s)) {
      lastWindow = now;
      game_ = cs2::findMainWindow(proc_.pid());
    }

    // Hotkeys. Panic works from anywhere; the mode toggle only while the game has focus.
    const bool focused = gameFocused();
    const bool panicDown = keyDown(cfg.panicKey);
    if (panicDown && !panicPrev) {
      panicked_.store(true);
      panicEvents_.fetch_add(1);
      core_->stop();
      if (cal_.phase == CalPhase::Countdown) setCalibration(CalPhase::Idle, 0, "calibration cancelled (panic key)");
    }
    panicPrev = panicDown;
    const bool modeDown = focused && keyDown(cfg.modeToggleKey);
    if (modeDown && !modePrev) modeToggleEvents_.fetch_add(1);
    modePrev = modeDown;
    if (!cfg.enabled) panicked_.store(false);  // panic is cleared by enabling aim again

    // Live state and entity frame.
    Live live;
    const char* why = "cs2.exe not attached";
    const bool liveOk = proc_.isOpen() && readLive(live, why);
    (void)buffer_.fetch(*frame_, frameSeq_);  // copies only when a newer frame exists; frameSeq_ tracks it
    const bool frameFresh = frameSeq_ != 0 && frame_->attached && now - frame_->stamp < kFrameMaxAge;
    bool cursorKnown = false;
    const bool hidden = cursorHidden(cursorKnown);

    // Calibration requests and the countdown.
    const int req = calRequest_.exchange(0);
    if (req == 1 && cal_.phase != CalPhase::Running) {
      core_->stop();
      calEnd = now + kCalibrationCountdown;
      setCalibration(CalPhase::Countdown, 5, "");
    } else if (req == 2 && (cal_.phase == CalPhase::Countdown || cal_.phase == CalPhase::Running)) {
      setCalibration(CalPhase::Idle, 0, "calibration cancelled");
    }
    const bool calibrating = cal_.phase == CalPhase::Countdown;
    if (calibrating) {
      const int secs = std::max(0, static_cast<int>(std::chrono::duration_cast<std::chrono::seconds>(calEnd - now).count()) + 1);
      setCalibration(CalPhase::Countdown, secs,
                     sfmt("starts in %d s: close the menu, click the game window, stand still, look at the horizon, "
                          "hands OFF the mouse",
                          secs));
      if (now >= calEnd) {
        setCalibration(CalPhase::Running, 0, "running...");
        MouseScale scale;
        float latency = 0.0f;
        std::string result;
        const bool ok = calibrate(st, scale, latency, result);
        if (ok) {
          {
            std::lock_guard lk(mu_);
            calScale_ = scale;
            calLatencyMs_ = latency;
            calReady_ = true;
          }
          setCalibration(CalPhase::Succeeded, 0, result);
          logf("aim: calibration %s", result.c_str());
        } else {
          setCalibration(CalPhase::Failed, 0, "FAILED: " + result);
          logf("aim: calibration failed: %s", result.c_str());
        }
        sender_.reset();
        lastTick = Clock::now();
        continue;
      }
    }

    // Publish the readout and gates, then decide.
    AimStatus st2;
    st2.attached = proc_.isOpen();
    st2.panicked = panicked_.load();
    st2.live.valid = liveOk;
    st2.live.cursorHidden = hidden;
    st2.live.gameFocused = focused;
    if (liveOk) {
      st2.live.viewPitch = live.view.pitch;
      st2.live.viewYaw = live.view.yaw;
      st2.live.camPitch = live.camera.pitch;
      st2.live.camYaw = live.camera.yaw;
      st2.live.cameraDeviationDeg = live.cameraDeviation;
      st2.live.viewVsPawnDeg = live.viewVsPawn;
      st2.live.alive = live.health > 0 && live.life == 0;
      st2.live.scoped = live.scoped;
    } else {
      setText(st2.live.whyInvalid, why);
    }
    {
      std::lock_guard lk(mu_);
      status_.live = st2.live;  // buildGates reads the previous reading for the cursor row
    }
    buildGates(cfg, liveOk, st2);

    Guards g;
    g.enabled = cfg.enabled && !calibrating;
    g.panicked = panicked_.load();
    g.gatesReady = st2.ready;
    g.processOk = proc_.isOpen() && liveOk;
    g.gameFocused = focused;
    g.menuClosed = !menuOpen_.load(std::memory_order_relaxed);
    g.cursorOk = !cfg.requireHiddenCursor || (cursorKnown && hidden);
    g.localAlive = liveOk && live.health > 0 && live.life == 0;
    g.notScoped = liveOk && !live.scoped;
    g.viewAgrees = liveOk && live.viewVsPawn <= kViewAgreeDegrees;
    g.cameraOk = liveOk && live.cameraOk;
    g.frameFresh = frameFresh;
    g.keyHeld = keyDown(cfg.activationKey);

    TickInput in;
    in.dt = dt;
    in.guards = g;
    in.camera = live.camera;
    in.eye = live.eye;
    in.frame = frame_.get();
    in.visibleOnlyAllowed = aimSpottedTimingVerified(o_) && aimMissingForVisibleOnly(o_).empty();
    core_->tick(in);

    if (now - lastPublish >= 50ms) {
      lastPublish = now;
      st2.core = core_->stats();
      st2.tickHz = hz;
      st2.cal = cal_;
      std::lock_guard lk(mu_);
      status_ = st2;
    }

    const bool active = cfg.enabled && st2.ready && proc_.isOpen();
    limiter.wait(active ? kAimTickHz : kIdleTickHz);
  }
  core_->stop();
}

}  // namespace cs2wall::aim
