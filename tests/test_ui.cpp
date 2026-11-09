// Headless UI check: renders the menu (ESP + Aim tabs) and the aim overlay through a real Dear ImGui
// context with no graphics backend, against many fabricated aim statuses. ImGui is built with
// aborting assertions (tests/imgui_test_config.h), so any unbalanced Push/Pop, Begin/End or
// BeginDisabled/EndDisabled fails the test. It also checks that merely rendering never edits the config.
//
// Each tab is selected explicitly (a tab body is only submitted while its tab is selected), and a mouse
// sweep over every row of both tabs uses ImGui's own ID-conflict counter (the one behind the
// "visible items with conflicting ID" tooltip) to find widgets that share an ID.
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

#include <imgui.h>
#include <imgui_internal.h>

#include "aim/AimController.h"
#include "config/Config.h"
#include "overlay/AimOverlay.h"
#include "ui/MenuPanel.h"

using namespace cs2wall;

void cs2wall_imgui_assert(const char* expr, const char* file, int line) {
  std::printf("IMGUI ASSERT: %s (%s:%d)\n", expr, file, line);
  std::fflush(stdout);
  std::exit(2);
}

static int g_failed = 0;
#define CHECK(cond)                                         \
  do {                                                      \
    if (!(cond)) {                                          \
      std::printf("FAIL line %d: %s\n", __LINE__, #cond);   \
      ++g_failed;                                           \
    }                                                       \
  } while (0)

static void fill(char* dst, std::size_t n, char c) {  // worst-case text lengths: every byte used
  std::memset(dst, c, n - 1);
  dst[n - 1] = '\0';
}

static aim::AimStatus makeStatus(int variant) {
  aim::AimStatus st;
  if (variant == 0) return st;  // all zeros: not attached, no gates, idle calibration

  const char* names[] = {"Aim offsets", "Game attached, build matches", "Local state readable", "Mouse scale calibrated",
                         "Input latency measured", "Visible only", "Recoil compensation", "Scoped aim", "Hidden-cursor guard"};
  for (int i = 0; i < 9; ++i) {
    aim::GateStatus& g = st.gates[static_cast<std::size_t>(i)];
    std::snprintf(g.name, sizeof(g.name), "%s", names[i]);
    g.ok = (i % 3) == 0;
    g.required = i < 5;
    if (variant == 2) fill(g.detail, sizeof(g.detail), 'x');
    else std::snprintf(g.detail, sizeof(g.detail), "detail for gate %d", i);
  }
  st.gateCount = 9;
  st.ready = variant == 2;
  st.visibleOnlyUnlocked = variant == 2;  // exercises both the locked and the unlocked "Visible only" checkbox
  st.attached = true;
  st.panicked = variant == 1;
  st.tickHz = 249.7f;
  st.live.valid = variant != 3;
  std::snprintf(st.live.whyInvalid, sizeof(st.live.whyInvalid), "no local pawn (not in a match)");
  st.live.viewPitch = 1.5f;
  st.live.viewYaw = -120.0f;
  st.live.camPitch = 1.4f;
  st.live.camYaw = -119.9f;
  st.live.cameraDeviationDeg = 0.1f;
  st.live.cursorHidden = true;
  st.live.gameFocused = true;
  st.live.alive = true;
  st.core.state = static_cast<aim::AimState>(variant % 5);
  st.core.blocker = static_cast<aim::Blocker>(variant % 15);
  st.core.targetSlot = 7;
  st.core.hitbox = aim::Hitbox::Neck;
  st.core.targetAngleDeg = 2.5f;
  st.core.humanizer.phase = aim::MovePhase::Track;
  st.core.input.calls = 123456;
  st.core.input.totalX = -4242;
  st.cal.phase = static_cast<aim::CalPhase>(variant % 5);
  st.cal.countdownSeconds = 3;
  if (variant == 2) fill(st.cal.message, sizeof(st.cal.message), 'm');
  else std::snprintf(st.cal.message, sizeof(st.cal.message), "starts in 3 s: close the menu");
  return st;
}

static ImGuiTabBar* firstTabBar() {
  ImGuiContext& g = *ImGui::GetCurrentContext();
  return g.TabBars.GetMapSize() > 0 ? g.TabBars.GetByIndex(0) : nullptr;
}

// Takes effect on the next frame. Returns false when the tab bar does not exist yet.
static bool selectTab(int index) {
  ImGuiTabBar* tb = firstTabBar();
  if (!tb || index < 0 || index >= tb->Tabs.Size) return false;
  tb->NextSelectedTabId = tb->Tabs[index].ID;
  return true;
}

static bool tabIsVisible(int index) {
  const ImGuiTabBar* tb = firstTabBar();
  return tb && index >= 0 && index < tb->Tabs.Size && tb->VisibleTabId == tb->Tabs[index].ID;
}

struct IdConflict {
  ImGuiID id = 0;
  float x = 0.0f, y = 0.0f;
  int items = 0;
};

// Moves the mouse over a grid of points covering the window. For each point: one frame so the item under
// the mouse becomes "hovered", a second frame in which every widget with that same ID is counted.
static void sweepForConflicts(const std::function<void()>& drawFrame, float yBegin, float yEnd,
                              std::vector<IdConflict>& found) {
  ImGuiIO& io = ImGui::GetIO();
  ImGuiContext& g = *ImGui::GetCurrentContext();
  const float columns[] = {60.0f, 150.0f, 262.0f, 300.0f, 400.0f};
  for (float y = yBegin; y < yEnd; y += 8.0f) {
    for (float x : columns) {
      io.AddMousePosEvent(x, y);
      for (int f = 0; f < 2; ++f) {
        ImGui::NewFrame();
        drawFrame();
        if (f == 1 && g.HoveredIdPreviousFrame != 0 && g.HoveredIdPreviousFrameItemCount > 1) {
          bool known = false;
          for (const IdConflict& c : found) known = known || c.id == g.HoveredIdPreviousFrame;
          if (!known) found.push_back({g.HoveredIdPreviousFrame, x, y, g.HoveredIdPreviousFrameItemCount});
        }
        ImGui::Render();
      }
    }
  }
}

// Harness self-check: two buttons with the same label MUST be reported as a conflict.
static bool detectorSeesKnownConflict() {
  ImGuiIO& io = ImGui::GetIO();
  ImGuiContext& g = *ImGui::GetCurrentContext();
  bool seen = false;
  io.AddMousePosEvent(30.0f, 34.0f);
  for (int f = 0; f < 4; ++f) {
    ImGui::NewFrame();
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(ImVec2(300, 200));
    ImGui::Begin("conflict_probe");
    ImGui::Button("same");
    ImGui::Button("same");
    if (f >= 2 && g.HoveredIdPreviousFrame != 0 && g.HoveredIdPreviousFrameItemCount > 1) seen = true;
    ImGui::End();
    ImGui::Render();
  }
  return seen;
}

int main() {
  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  ImGuiIO& io = ImGui::GetIO();
  io.DisplaySize = ImVec2(1280.0f, 720.0f);
  io.DeltaTime = 1.0f / 60.0f;
  io.IniFilename = nullptr;
  unsigned char* pixels = nullptr;
  int fw = 0, fh = 0;
  io.Fonts->GetTexDataAsRGBA32(&pixels, &fw, &fh);  // builds the atlas; no texture is uploaded anywhere
  CHECK(pixels != nullptr && fw > 0 && fh > 0);

  char* negativeFlag = nullptr;
  std::size_t negativeLen = 0;
  const bool negativeControl = _dupenv_s(&negativeFlag, &negativeLen, "CS2WALL_UI_NEGATIVE") == 0 && negativeFlag != nullptr;
  std::free(negativeFlag);
  if (negativeControl) {  // harness self-check: this MUST abort with exit code 2
    ImGui::NewFrame();
    ImGui::PopID();
    ImGui::Render();
    std::printf("negative control did NOT trigger an ImGui assertion: the harness is blind\n");
    return 3;
  }

  std::array<float, 16> matrix{};  // a valid-looking matrix: hfov 90 => row0 = (0,-1,0,0), forward = +X
  matrix[1] = -1.0f;
  matrix[6] = 1.0f;
  matrix[8] = 1.0001f;
  matrix[11] = -0.1f;
  matrix[12] = 1.0f;

  // The harness must see a known conflict, otherwise a clean sweep below would prove nothing.
  CHECK(detectorSeesKnownConflict());

  {  // prime the menu once so the tab bar exists and tabs can be selected
    Config cfg;
    const aim::AimStatus st = makeStatus(1);
    ui::MenuStatus ms;
    ms.aim = &st;
    ms.readerState = "attached";
    ms.matrixState = "ok";
    ms.lastMessage = "message";
    for (int pass = 0; pass < 3; ++pass) {
      ImGui::NewFrame();
      (void)ui::drawMenu(cfg, ms);
      ImGui::Render();
    }
  }
  CHECK(firstTabBar() != nullptr);
  CHECK(firstTabBar() && firstTabBar()->Tabs.Size == 2);  // "ESP" and "Aim"

  int frames = 0;
  for (int variant = 0; variant < 5; ++variant) {
    const aim::AimStatus st = makeStatus(variant);
    for (aim::AimMode mode : {aim::AimMode::Soft, aim::AimMode::Blatant}) {
      for (bool debug : {true, false}) {
        for (bool enabled : {true, false}) {
          for (int tab = 0; tab < 2; ++tab) {  // 0 = ESP, 1 = Aim: a tab body only runs while its tab is selected
            Config cfg;
            cfg.aim.mode = mode;
            cfg.aim.showDebugStats = debug;
            cfg.aim.enabled = enabled;
            cfg.aim.mouseScale = {-0.022f, 0.022f};
            cfg.aim.inputLatencyMs = 18.0f;
            cfg.clamp();
            const aim::AimConfig before = cfg.aim;

            ui::MenuStatus ms;
            ms.aim = variant == 4 ? nullptr : &st;  // variant 4 also covers "aim module not running"
            ms.readerState = "attached";
            ms.matrixState = "ok";
            ms.lastMessage = "message";
            CHECK(selectTab(tab));
            for (int pass = 0; pass < 3; ++pass) {  // a few frames: ImGui sizes/layouts settle after the first
              ImGui::NewFrame();
              (void)ui::drawMenu(cfg, ms);
              esp::drawAimOverlay(ImGui::GetBackgroundDrawList(), cfg, st, matrix, true, 1280.0f, 720.0f);
              esp::drawAimOverlay(ImGui::GetBackgroundDrawList(), cfg, st, matrix, false, 1280.0f, 720.0f);
              ImGui::Render();
              ++frames;
              const ImDrawData* dd = ImGui::GetDrawData();
              CHECK(dd && dd->CmdListsCount > 0 && dd->TotalVtxCount > 0);
            }
            CHECK(tabIsVisible(tab));  // the tab we asked for really was the one whose body ran
            CHECK(cfg.aim == before);  // drawing alone never changes a setting
          }
        }
      }
    }
  }
  CHECK(frames == 5 * 2 * 2 * 2 * 2 * 3);

  // ---- widget ID conflicts: sweep the whole menu, once per tab and mode ----
  {
    ImGuiIO& io2 = ImGui::GetIO();
    io2.DisplaySize = ImVec2(1280.0f, 4200.0f);  // tall enough that no row is scrolled or clipped away
    struct Scenario {
      const char* name;
      int tab;
      aim::AimMode mode;
      int statusVariant;
    };
    const Scenario scenarios[] = {{"ESP tab", 0, aim::AimMode::Soft, 1},
                                  {"Aim tab, soft, debug stats on, visible-only locked", 1, aim::AimMode::Soft, 1},
                                  {"Aim tab, blatant, visible-only unlocked", 1, aim::AimMode::Blatant, 2}};
    for (const Scenario& sc : scenarios) {
      Config cfg;  // showDebugStats defaults to true: the header that follows the checkbox is part of the sweep
      cfg.aim.mode = sc.mode;
      cfg.aim.mouseScale = {-0.022f, 0.022f};
      cfg.aim.inputLatencyMs = 18.0f;
      cfg.clamp();
      const aim::AimStatus st = makeStatus(sc.statusVariant);
      ui::MenuStatus ms;
      ms.aim = &st;
      ms.readerState = "attached";
      ms.matrixState = "ok";
      ms.lastMessage = "message";
      const auto drawFrame = [&] { (void)ui::drawMenu(cfg, ms); };

      CHECK(selectTab(sc.tab));
      io2.AddMousePosEvent(-1000.0f, -1000.0f);  // parked outside the window while the layout settles
      for (int pass = 0; pass < 4; ++pass) {
        ImGui::NewFrame();
        drawFrame();
        ImGui::Render();
        if (pass == 0) ImGui::SetWindowSize("cs2wall", ImVec2(440.0f, 4000.0f));
      }
      CHECK(tabIsVisible(sc.tab));
      {
        const ImGuiWindow* w = ImGui::FindWindowByName("cs2wall");
        CHECK(w != nullptr && w->ScrollMax.y == 0.0f);  // everything fits: nothing is scrolled or clipped out of the sweep
      }

      std::vector<IdConflict> found;
      sweepForConflicts(drawFrame, 40.0f, 4040.0f, found);
      for (const IdConflict& c : found) {
        std::printf("ID CONFLICT [%s]: id 0x%08X shared by %d widgets, first seen with the mouse at (%.0f, %.0f)\n",
                    sc.name, static_cast<unsigned>(c.id), c.items, c.x, c.y);
        ++g_failed;
      }
    }
  }

  ImGui::DestroyContext();
  if (g_failed == 0) std::printf("all ui checks passed (%d frames rendered)\n", frames);
  return g_failed == 0 ? 0 : 1;
}
