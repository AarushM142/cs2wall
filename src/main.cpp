// cs2wall: external CS2 ESP overlay. This file only wires the modules together.
//
//   Cs2Reader (thread) -> EntityBuffer -> EntityManager (filter) -> EspRenderer -> ImGui -> D3D11 -> OverlayWindow
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <thread>

#include <Windows.h>

#include <imgui.h>

#include "aim/AimController.h"
#include "config/Config.h"
#include "core/Entity.h"
#include "core/EntityBuffer.h"
#include "core/FrameTiming.h"
#include "core/Log.h"
#include "cs2/AimProbe.h"
#include "cs2/Cs2Reader.h"
#include "cs2/Diagnose.h"
#include "cs2/Offsets.h"
#include "entities/EntityManager.h"
#include "overlay/AimOverlay.h"
#include "overlay/D3D11Context.h"
#include "overlay/EspRenderer.h"
#include "overlay/OverlayWindow.h"
#include "ui/ImGuiLayer.h"
#include "ui/MenuPanel.h"

using namespace cs2wall;
namespace fs = std::filesystem;

namespace {
std::atomic<bool> g_quit{false};

BOOL WINAPI onConsoleCtrl(DWORD) {
  g_quit = true;
  return TRUE;
}

fs::path exeDirectory() {
  wchar_t buf[MAX_PATH * 2] = {};
  const DWORD n = GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(std::size(buf)));
  return n ? fs::path(buf).parent_path() : fs::current_path();
}

// --aim-status: runs the reader and the aim controller WITHOUT the overlay and with aim hard-disabled,
// then prints the gates and the live readings. It can never produce input; use it to see which gates
// are open (offsets, build, local state, cursor guard) before enabling aim.
int runAimStatus(const cs2::Offsets& offsets, bool ignoreBuild, int seconds) {
  EntityBuffer buffer;
  cs2::Cs2Reader reader(offsets, buffer, ignoreBuild);
  reader.start();
  aim::AimController controller(offsets, buffer);
  aim::AimConfig cfg;
  cfg.enabled = false;  // fixed: this mode never moves the mouse
  controller.setConfig(cfg);
  controller.start();

  seconds = std::clamp(seconds, 2, 120);
  logf("aim-status: read-only for %d s (aim is disabled in this mode, no input is sent)", seconds);
  for (int s = 1; s <= seconds && !g_quit; ++s) {
    std::this_thread::sleep_for(std::chrono::seconds(1));
    const aim::AimStatus st = controller.status();
    if (st.live.valid)
      logf("t=%2ds attached=%d view(%.2f %.2f) camera(%.2f %.2f) dev=%.3f viewVsPawn=%.3f alive=%d scoped=%d focused=%d "
           "cursorHidden=%d reader=%s",
           s, st.attached, st.live.viewPitch, st.live.viewYaw, st.live.camPitch, st.live.camYaw,
           st.live.cameraDeviationDeg, st.live.viewVsPawnDeg, st.live.alive, st.live.scoped, st.live.gameFocused,
           st.live.cursorHidden, cs2::toString(reader.state()));
    else
      logf("t=%2ds attached=%d live state: %s | reader=%s", s, st.attached, st.live.whyInvalid, cs2::toString(reader.state()));
  }
  const aim::AimStatus st = controller.status();
  logf("aim-status: gates (ready=%d, state=%s, blocker=%s, input events=%llu):", st.ready, aim::toString(st.core.state),
       aim::toString(st.core.blocker), static_cast<unsigned long long>(st.core.input.calls));
  for (int i = 0; i < st.gateCount; ++i) {
    const aim::GateStatus& g = st.gates[static_cast<std::size_t>(i)];
    logf("  [%s] %s: %s", g.ok ? "ok" : (g.required ? "CLOSED" : "locked"), g.name, g.detail);
  }
  controller.stop();
  reader.stop();
  return 0;
}

// Recreates D3D + ImGui after device loss; returns false if the graphics stack cannot come back.
bool buildGraphics(OverlayWindow& overlay, D3D11Context& d3d, ui::ImGuiLayer& gui) {
  gui.shutdown();
  if (!d3d.create(overlay.hwnd(), overlay.width(), overlay.height())) return false;
  return gui.init(overlay.hwnd(), d3d.device(), d3d.context());
}
}  // namespace

int main(int argc, char** argv) {
  bool ignoreBuild = false;
  bool diagnose = false;
  int aimProbeSeconds = 0;  // --aim-probe <seconds>: read-only watch of aim candidate values
  int aimStatusSeconds = 0;  // --aim-status [seconds]: read-only print of the aim gates and live readings
  std::string offsetsDirArg;  // --offsets <dir>: use another offsets folder instead of <exe>/offsets
  for (int i = 1; i < argc; ++i) {
    if (std::strcmp(argv[i], "--ignore-build") == 0) ignoreBuild = true;
    if (std::strcmp(argv[i], "--diagnose") == 0) diagnose = true;
    if (std::strcmp(argv[i], "--offsets") == 0 && i + 1 < argc) offsetsDirArg = argv[++i];
    if (std::strcmp(argv[i], "--aim-probe") == 0) aimProbeSeconds = (i + 1 < argc) ? std::atoi(argv[++i]) : 20;
    if (std::strcmp(argv[i], "--aim-status") == 0)
      aimStatusSeconds = (i + 1 < argc && argv[i + 1][0] != '-') ? std::atoi(argv[++i]) : 5;
  }

  SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
  SetConsoleCtrlHandler(onConsoleCtrl, TRUE);

  const fs::path root = exeDirectory();
  const fs::path configPath = root / "config" / "esp_config.json";

  const fs::path offsetsDir = offsetsDirArg.empty() ? root / "offsets" : fs::path(offsetsDirArg);
  cs2::Offsets offsets;
  std::string error;
  if (!cs2::loadOffsets(offsetsDir, offsets, error)) {
    logf("offsets failed to load from %s:\n%s", offsetsDir.string().c_str(), error.c_str());
    return 1;
  }
  logf("offsets loaded: dump build %d", offsets.buildNumber);
  if (diagnose) return cs2::runDiagnose(offsets);
  if (aimProbeSeconds > 0) return cs2::runAimProbe(offsets, aimProbeSeconds);
  if (aimStatusSeconds > 0) return runAimStatus(offsets, ignoreBuild, aimStatusSeconds);

  Config cfg;
  if (!Config::load(configPath, cfg, error)) {
    // Keep the unreadable file as .bak so saving defaults later does not destroy it.
    logf("config: %s (using defaults, old file kept as .bak)", error.c_str());
    std::error_code ec;
    fs::copy_file(configPath, fs::path(configPath).concat(".bak"), fs::copy_options::overwrite_existing, ec);
  }

  EntityBuffer buffer;
  cs2::Cs2Reader reader(offsets, buffer, ignoreBuild);
  reader.setReadHz(cfg.readHz);

  OverlayWindow overlay;
  D3D11Context d3d;
  ui::ImGuiLayer gui;
  if (!overlay.create(GetModuleHandleW(nullptr))) return 1;
  if (!buildGraphics(overlay, d3d, gui)) {
    logf("graphics initialisation failed");
    return 1;
  }
  reader.start();

  // Aim runs on its own thread with its own read-only handle. It stays idle (and reports why) until
  // aim is enabled in the config and every required gate is open.
  aim::AimController aimCtl(offsets, buffer);
  aimCtl.start();

  EntityManager entities;
  FrameStats stats;
  FrameLimiter limiter;
  bool menuOpen = false;
  bool keyWasDown = false;
  std::string message;
  auto lastFrame = std::chrono::steady_clock::now();

  logf("running. Menu key: virtual-key 0x%02X (INSERT by default). Ctrl+C or the menu Exit button quits.",
       cfg.menuVirtualKey);

  while (!g_quit && !overlay.closeRequested()) {
    MSG msg;
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
      if (msg.message == WM_QUIT) g_quit = true;
      TranslateMessage(&msg);
      DispatchMessageW(&msg);
    }

    HWND game = reader.gameWindow();
    const bool keyDown = (GetAsyncKeyState(cfg.menuVirtualKey) & 0x8000) != 0;
    if (keyDown && !keyWasDown) {
      menuOpen = !menuOpen;
      overlay.setInteractive(menuOpen, game);
    }
    keyWasDown = keyDown;

    // Aim sync runs every iteration, also while the overlay is hidden, so a panic press is never left pending.
    aimCtl.setMenuOpen(menuOpen);
    aimCtl.setConfig(cfg.aim);
    if (aimCtl.consumePanic()) {
      cfg.aim.enabled = false;
      message = "AIM PANIC: aim disabled (tick Enable aim to re-arm)";
    }
    if (aimCtl.consumeModeToggle()) {
      cfg.aim.mode = cfg.aim.mode == aim::AimMode::Soft ? aim::AimMode::Blatant : aim::AimMode::Soft;
      message = std::string("aim mode: ") + aim::toString(cfg.aim.mode);
    }
    {
      aim::MouseScale measured;
      float latencyMs = 0.0f;
      if (aimCtl.takeCalibration(measured, latencyMs)) {
        cfg.aim.mouseScale = measured;
        cfg.aim.inputLatencyMs = latencyMs;
        cfg.clamp();
        message = "calibration applied (not saved yet: press Save config)";
      }
    }
    reader.setReadHz(cfg.aim.enabled ? std::max(cfg.readHz, 250) : cfg.readHz);

    const bool gameUsable = game && IsWindow(game) && !IsIconic(game);
    const HWND fg = GetForegroundWindow();
    const bool focused = !cfg.onlyWhenGameFocused || fg == game || fg == overlay.hwnd();
    const bool shouldShow = gameUsable && (focused || menuOpen);

    if (gameUsable && overlay.fitTo(game)) d3d.resize(overlay.width(), overlay.height());
    overlay.show(shouldShow);
    if (!shouldShow) {
      Sleep(50);
      lastFrame = std::chrono::steady_clock::now();
      continue;
    }

    if (d3d.deviceLost()) {
      logf("D3D device lost: rebuilding graphics");
      if (!buildGraphics(overlay, d3d, gui)) {
        logf("could not rebuild graphics, exiting");
        break;
      }
    }

    const auto now = std::chrono::steady_clock::now();
    stats.tick(std::chrono::duration<double>(now - lastFrame).count());
    lastFrame = now;

    const FilterSettings filter{cfg.enemiesOnly, cfg.showLocalPlayer,
                                cfg.maxDistanceMeters > 0.0f ? cfg.maxDistanceMeters / kUnitsToMeters : 0.0f};
    entities.update(buffer, filter);

    d3d.beginFrame();
    gui.newFrame();
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    const float w = static_cast<float>(overlay.width());
    const float h = static_cast<float>(overlay.height());

    const aim::AimStatus aimStatus = aimCtl.status();
    char hud[160];
    if (entities.active()) {
      esp::drawPlayers(dl, entities, cfg, w, h);
      esp::drawAimOverlay(dl, cfg, aimStatus, entities.viewMatrixRaw(),
                          entities.matrixStatus() == math::MatrixStatus::Ok, w, h);
    } else {
      std::snprintf(hud, sizeof(hud), "cs2wall: %s%s%s", cs2::toString(reader.state()),
                    entities.attached() ? " | view matrix: " : "",
                    entities.attached() ? math::toString(entities.matrixStatus()) : "");
      esp::drawHud(dl, hud, ImVec2(10.0f, 30.0f), IM_COL32(255, 200, 60, 255));
    }
    if (cfg.showStats) {
      std::snprintf(hud, sizeof(hud), "%.0f FPS  %.2f ms", stats.fps(), stats.avgMs());
      esp::drawHud(dl, hud, ImVec2(10.0f, 10.0f), IM_COL32(120, 255, 120, 255));
    }

    if (menuOpen) {
      ui::MenuStatus status;
      status.readerState = cs2::toString(reader.state());
      status.matrixState = math::toString(entities.matrixStatus());
      status.buildSeen = reader.buildSeen();
      status.buildExpected = offsets.buildNumber;
      status.playersRead = entities.playerCount();
      status.playersDrawn = entities.visibleCount();
      status.stats = &stats;
      status.lastMessage = message.c_str();
      status.aim = &aimStatus;
      const ui::MenuActions act = ui::drawMenu(cfg, status);
      if (act.startCalibration) aimCtl.requestCalibration();
      if (act.cancelCalibration) aimCtl.cancelCalibration();
      if (act.resetDefaults) {
        const aim::MouseScale keepScale = cfg.aim.mouseScale;  // a measurement, not a preference: survives a reset
        const float keepLatency = cfg.aim.inputLatencyMs;
        cfg = Config{};
        cfg.aim.mouseScale = keepScale;
        cfg.aim.inputLatencyMs = keepLatency;
        message = "defaults restored, aim calibration kept (not saved yet)";
      }
      if (act.save) {
        std::string err;
        message = cfg.save(configPath, err) ? "config saved" : ("save failed: " + err);
      }
      if (act.exitApp) g_quit = true;
    }

    gui.render();
    if (!d3d.present() && !d3d.deviceLost()) logf("Present failed");
    limiter.wait(cfg.refreshHz);
  }

  // Normal shutdown and every early exit share this path: the destructors of gui, d3d, overlay
  // and reader (in that order) release everything; the reader thread is joined first-class.
  // Aim stops first so no input can be produced while the rest tears down.
  aimCtl.stop();
  reader.stop();
  return 0;
}
