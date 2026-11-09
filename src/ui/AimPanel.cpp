#include "ui/AimPanel.h"

#include <cstdio>
#include <utility>

#include <Windows.h>
#include <imgui.h>

namespace cs2wall::ui {

namespace {
using namespace aim;

const ImVec4 kGreen{0.35f, 0.90f, 0.35f, 1.0f};
const ImVec4 kRed{1.00f, 0.35f, 0.35f, 1.0f};
const ImVec4 kAmber{1.00f, 0.80f, 0.25f, 1.0f};
const ImVec4 kGrey{0.65f, 0.65f, 0.65f, 1.0f};

// ---- key names and the "press a key" picker ----

const char* keyName(int vk, char (&buf)[48]) {
  switch (vk) {
    case 0: return "None";
    case VK_LBUTTON: return "Mouse Left";
    case VK_RBUTTON: return "Mouse Right";
    case VK_MBUTTON: return "Mouse Middle";
    case VK_XBUTTON1: return "Mouse Side 1";
    case VK_XBUTTON2: return "Mouse Side 2";
    default: break;
  }
  const bool extended = vk == VK_INSERT || vk == VK_DELETE || vk == VK_HOME || vk == VK_END || vk == VK_PRIOR ||
                        vk == VK_NEXT || vk == VK_LEFT || vk == VK_RIGHT || vk == VK_UP || vk == VK_DOWN ||
                        vk == VK_NUMLOCK || vk == VK_RCONTROL || vk == VK_RMENU;
  const LONG scan = static_cast<LONG>(MapVirtualKeyW(static_cast<UINT>(vk), MAPVK_VK_TO_VSC));
  wchar_t wide[40] = {};
  if (scan != 0 && GetKeyNameTextW((scan << 16) | (extended ? (1 << 24) : 0), wide, 40) > 0 &&
      WideCharToMultiByte(CP_UTF8, 0, wide, -1, buf, static_cast<int>(sizeof(buf)), nullptr, nullptr) > 0)
    return buf;
  std::snprintf(buf, sizeof(buf), "VK 0x%02X", vk);
  return buf;
}

int g_capturingId = 0;       // which picker is waiting for a key (0 = none)
bool g_waitForRelease = false;

// First pressed key in 1..0xFE, skipping left/right mouse (the picker is operated with them).
int pollPressedKey() {
  for (int vk = 1; vk < 0xFF; ++vk) {
    if (vk == VK_LBUTTON || vk == VK_RBUTTON) continue;
    if (GetAsyncKeyState(vk) & 0x8000) return vk;
  }
  return 0;
}

bool anyKeyDown() {
  for (int vk = 1; vk < 0xFF; ++vk)
    if (GetAsyncKeyState(vk) & 0x8000) return true;
  return false;
}

// Returns true when the binding changed. Esc cancels; Backspace clears (when `allowNone`).
bool keyPicker(const char* label, int id, int& vk, bool allowNone) {
  bool changed = false;
  char name[48];
  char text[96];
  const bool capturing = g_capturingId == id;
  std::snprintf(text, sizeof(text), "%s##key%d", capturing ? "press a key..." : keyName(vk, name), id);
  ImGui::PushID(id);
  if (ImGui::Button(text, ImVec2(160, 0))) {
    g_capturingId = id;
    g_waitForRelease = true;  // the click that opened the picker must not be taken as the new key
  }
  ImGui::PopID();
  ImGui::SameLine();
  ImGui::TextUnformatted(label);
  if (capturing) {
    if (g_waitForRelease) {
      if (!anyKeyDown()) g_waitForRelease = false;
    } else if (GetAsyncKeyState(VK_ESCAPE) & 0x8000) {
      g_capturingId = 0;
    } else if (allowNone && (GetAsyncKeyState(VK_BACK) & 0x8000)) {
      vk = 0;
      changed = true;
      g_capturingId = 0;
    } else if (const int pressed = pollPressedKey(); pressed != 0 && pressed != VK_BACK) {
      vk = pressed;
      changed = true;
      g_capturingId = 0;
    }
  }
  return changed;
}

// ---- preset editor ----

void helpMarker(const char* text) {
  ImGui::SameLine();
  ImGui::TextDisabled("(?)");
  if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", text);
}

void editPreset(AimPreset& p, bool blatant, bool visibleOnlyUnlocked) {
  ImGui::TextDisabled("Tuning values are uncalibrated starting points, not game data.");
  ImGui::SliderFloat("FOV half-angle (deg)", &p.fovDegrees, 0.5f, blatant ? 180.0f : 15.0f, "%.1f");
  helpMarker("Cone around the crosshair, as a radius. Targets outside it are never picked.");
  if (blatant)
    ImGui::SliderFloat("Max speed (deg/s, 0 = unlimited)", &p.maxSpeedDegPerSec, 0.0f, 5000.0f, "%.0f");
  else
    ImGui::SliderFloat("Max speed (deg/s)", &p.maxSpeedDegPerSec, 10.0f, 2000.0f, "%.0f");
  ImGui::SliderFloat("Min move duration (ms)", &p.minDurationMs, blatant ? 0.0f : 20.0f, 1000.0f, "%.0f");
  helpMarker("Shortest time one move may take. Blatant: 0 ms with unlimited speed is an instant snap.");
  ImGui::SliderFloat("Tracking lag (ms)", &p.trackingTauMs, 0.0f, 500.0f, "%.0f");
  helpMarker("How loosely a moving target is followed after the move. 0 = locked on.");
  ImGui::SliderFloat("Reaction min (ms)", &p.reactionMinMs, 0.0f, 1000.0f, "%.0f");
  ImGui::SliderFloat("Reaction max (ms)", &p.reactionMaxMs, 0.0f, 1000.0f, "%.0f");
  ImGui::SliderFloat("Switch pause min (ms)", &p.switchDelayMinMs, 0.0f, 1000.0f, "%.0f");
  ImGui::SliderFloat("Switch pause max (ms)", &p.switchDelayMaxMs, 0.0f, 1000.0f, "%.0f");
  ImGui::SliderFloat("Overshoot chance", &p.overshootChance, 0.0f, 1.0f, "%.2f");
  ImGui::SliderFloat("Overshoot size (deg)", &p.overshootDegrees, 0.0f, 3.0f, "%.2f");
  ImGui::SliderFloat("Micro-jitter (deg)", &p.tremorDegrees, 0.0f, 0.5f, "%.3f");
  ImGui::SliderFloat("Aim-point offset (units)", &p.aimPointOffsetUnits, 0.0f, 6.0f, "%.1f");
  helpMarker("Random offset radius around the joint, chosen once per target. Real hitbox sizes are not loaded.");
  ImGui::SliderFloat("Switch hysteresis (deg)", &p.switchHysteresisDegrees, 0.0f, 20.0f, "%.1f");
  ImGui::Checkbox("Auto-switch targets while held", &p.autoSwitch);

  ImGui::Separator();
  ImGui::TextUnformatted("Hitbox priority (first enabled one inside the FOV is used):");
  int swapWith = -1, swapIdx = -1;
  for (int i = 0; i < kHitboxCount; ++i) {
    ImGui::PushID(i);
    ImGui::Checkbox("##en", &p.hitboxEnabled[static_cast<std::size_t>(i)]);
    ImGui::SameLine();
    ImGui::Text("%d. %s", i + 1, toString(p.hitboxPriority[static_cast<std::size_t>(i)]));
    ImGui::SameLine(200);
    if (i > 0 && ImGui::SmallButton("up")) {
      swapIdx = i;
      swapWith = i - 1;
    }
    ImGui::SameLine();
    if (i + 1 < kHitboxCount && ImGui::SmallButton("down")) {
      swapIdx = i;
      swapWith = i + 1;
    }
    ImGui::PopID();
  }
  if (swapIdx >= 0) {
    std::swap(p.hitboxPriority[static_cast<std::size_t>(swapIdx)], p.hitboxPriority[static_cast<std::size_t>(swapWith)]);
    const bool a = p.hitboxEnabled[static_cast<std::size_t>(swapIdx)];
    p.hitboxEnabled[static_cast<std::size_t>(swapIdx)] = p.hitboxEnabled[static_cast<std::size_t>(swapWith)];
    p.hitboxEnabled[static_cast<std::size_t>(swapWith)] = a;
  }

  ImGui::Separator();
  if (!visibleOnlyUnlocked) ImGui::BeginDisabled();
  ImGui::Checkbox("Visible only", &p.visibleOnly);
  if (!visibleOnlyUnlocked) {
    ImGui::EndDisabled();
    helpMarker("LOCKED: the spotted-bit timing is unverified. See the Gates section for how to unlock it.");
  }
  bool recoil = false;  // never stored: this option is locked off
  ImGui::BeginDisabled();
  ImGui::Checkbox("Recoil compensation", &recoil);
  ImGui::EndDisabled();
  helpMarker("LOCKED: no verified recoil model. Aiming at a target inside the cone already follows the camera, punch included.");
  p.recoilCompensation = false;
}

ImVec4 stateColor(AimState s) {
  switch (s) {
    case AimState::Track: return kGreen;
    case AimState::Acquire:
    case AimState::Cooldown: return kAmber;
    case AimState::Idle: return kGrey;
    case AimState::Disabled: return kRed;
  }
  return kGrey;
}
}  // namespace

AimPanelActions drawAimPanel(AimConfig& a, const AimStatus& st) {
  AimPanelActions act;

  // ---- headline ----
  ImGui::TextColored(stateColor(st.core.state), "State: %s", toString(st.core.state));
  ImGui::SameLine();
  ImGui::TextDisabled("| %s", toString(st.core.blocker));
  if (st.panicked) ImGui::TextColored(kRed, "PANIC key pressed: aim stopped. Tick Enable again to re-arm.");
  ImGui::TextDisabled("No detection guarantee: aim is behavioural humanization only.");

  // ---- gates ----
  if (ImGui::CollapsingHeader("Gates (what is known, what is not)", ImGuiTreeNodeFlags_DefaultOpen)) {
    for (int i = 0; i < st.gateCount; ++i) {
      const GateStatus& g = st.gates[static_cast<std::size_t>(i)];
      const ImVec4 col = g.ok ? kGreen : (g.required ? kRed : kAmber);
      ImGui::TextColored(col, "%s %s", g.ok ? "[ok]    " : (g.required ? "[CLOSED]" : "[locked]"), g.name);
      ImGui::Indent();
      ImGui::PushStyleColor(ImGuiCol_Text, kGrey);
      ImGui::TextWrapped("%s", g.detail);
      ImGui::PopStyleColor();
      ImGui::Unindent();
    }
    ImGui::Text("Aim ready: %s", st.ready ? "yes" : "NO (a required gate is closed)");
  }

  // ---- control ----
  if (ImGui::CollapsingHeader("Control", ImGuiTreeNodeFlags_DefaultOpen)) {
    ImGui::Checkbox("Enable aim", &a.enabled);
    int mode = a.mode == AimMode::Soft ? 0 : 1;
    if (ImGui::RadioButton("Soft", &mode, 0)) a.mode = AimMode::Soft;
    ImGui::SameLine();
    if (ImGui::RadioButton("Blatant", &mode, 1)) a.mode = AimMode::Blatant;
    keyPicker("Activation key (hold)", 1, a.activationKey, false);
    keyPicker("Panic key (stops aim)", 2, a.panicKey, true);
    keyPicker("Mode toggle key", 3, a.modeToggleKey, true);
    ImGui::TextDisabled("While a picker waits: Esc cancels, Backspace clears. Left/right mouse cannot be bound.");
    ImGui::Checkbox("Draw FOV circle", &a.drawFovCircle);
    ImGui::Checkbox("Debug stats", &a.showDebugStats);
    ImGui::Checkbox("Require hidden OS cursor", &a.requireHiddenCursor);
    helpMarker("Aim only while the cursor is hidden (in the game world). Unverified for CS2: the Gates section shows the live reading.");
    ImGui::InputScalar("Seed (0 = random per run)", ImGuiDataType_U64, &a.seed);
    helpMarker("Reproducible humanization when non-zero. Takes effect the next time cs2wall starts.");
  }

  // ---- active preset ----
  char title[48];
  std::snprintf(title, sizeof(title), "Preset: %s", toString(a.mode));
  if (ImGui::CollapsingHeader(title, ImGuiTreeNodeFlags_DefaultOpen)) {
    ImGui::PushID(static_cast<int>(a.mode));
    editPreset(a.mode == AimMode::Soft ? a.soft : a.blatant, a.mode == AimMode::Blatant, st.visibleOnlyUnlocked);
    ImGui::PopID();
  }

  // ---- calibration ----
  if (ImGui::CollapsingHeader("Calibration", ImGuiTreeNodeFlags_DefaultOpen)) {
    ImGui::TextWrapped(
        "Measures degrees per mouse count (signed) and the input latency by injecting small known mouse movements "
        "and reading the view back. Start it, close this menu, click the game window, stand still looking at the "
        "horizon and keep your hands off the mouse. Redo it after changing in-game sensitivity.");
    const bool busy = st.cal.phase == CalPhase::Countdown || st.cal.phase == CalPhase::Running;
    if (!busy) {
      if (ImGui::Button("Start calibration (5 s countdown)")) act.startCalibration = true;
    } else if (ImGui::Button("Cancel calibration")) {
      act.cancelCalibration = true;
    }
    if (st.cal.message[0]) {
      const ImVec4 col = st.cal.phase == CalPhase::Succeeded ? kGreen : (st.cal.phase == CalPhase::Failed ? kRed : kAmber);
      ImGui::PushStyleColor(ImGuiCol_Text, col);
      ImGui::TextWrapped("%s", st.cal.message);
      ImGui::PopStyleColor();
    }
    if (plausibleMouseScale(a.mouseScale))
      ImGui::Text("Stored: yaw %+.5f, pitch %+.5f deg/count, latency %.1f ms", a.mouseScale.yawPerCountX,
                  a.mouseScale.pitchPerCountY, a.inputLatencyMs);
    else
      ImGui::TextColored(kRed, "Stored: UNKNOWN (not calibrated)");
  }

  // ---- debug ----
  // The header label must differ from the "Debug stats" checkbox above: same label means same ImGui ID.
  if (a.showDebugStats && ImGui::CollapsingHeader("Live debug readout")) {
    const CoreStats& c = st.core;
    ImGui::Text("Aim thread: %.0f Hz, attached: %s", st.tickHz, st.attached ? "yes" : "no");
    if (st.live.valid) {
      ImGui::Text("View angles: pitch %.2f yaw %.2f", st.live.viewPitch, st.live.viewYaw);
      ImGui::Text("Camera (matrix): pitch %.2f yaw %.2f, deviation %.3f deg", st.live.camPitch, st.live.camYaw,
                  st.live.cameraDeviationDeg);
      ImGui::Text("View vs pawn v_angle: %.3f deg | alive %d scoped %d focused %d cursor hidden %d", st.live.viewVsPawnDeg,
                  st.live.alive, st.live.scoped, st.live.gameFocused, st.live.cursorHidden);
    } else {
      ImGui::TextColored(kAmber, "Live state: %s", st.live.whyInvalid);
    }
    ImGui::Text("Target: slot %d, %s, %.2f deg from crosshair (selector: %s)", c.targetSlot, toString(c.hitbox),
                c.targetAngleDeg, toString(c.lastKind));
    ImGui::Text("Humanizer: %s, error %.3f deg, last step %.3f deg, peak %.0f deg/s", toString(c.humanizer.phase),
                c.humanizer.errorDeg, c.humanizer.lastStepDeg, c.humanizer.peakSpeedDegPerSec);
    ImGui::Text("Last delay %.0f ms | engagements %llu (switches %d) | moves %d, overshoots %d", c.humanizer.lastDelayMs,
                static_cast<unsigned long long>(c.engagements), c.humanizer.switches, c.humanizer.moves,
                c.humanizer.overshoots);
    ImGui::Text("In flight: %.3f deg | releases %llu | ticks %llu", c.inflightDeg,
                static_cast<unsigned long long>(c.releases), static_cast<unsigned long long>(c.ticks));
    ImGui::Text("Input: %llu events, net counts (%lld, %lld), %llu refused, %llu rejected, last error %u",
                static_cast<unsigned long long>(c.input.calls), static_cast<long long>(c.input.totalX),
                static_cast<long long>(c.input.totalY), static_cast<unsigned long long>(c.input.failures),
                static_cast<unsigned long long>(c.input.rejected), c.input.lastError);
  }
  return act;
}

}  // namespace cs2wall::ui
