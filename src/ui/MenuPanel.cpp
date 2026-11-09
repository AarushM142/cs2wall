#include "ui/MenuPanel.h"

#include <imgui.h>

#include "ui/AimPanel.h"

namespace cs2wall::ui {

namespace {
void drawEspTab(Config& cfg, const MenuStatus& st) {
  if (ImGui::CollapsingHeader("Status", ImGuiTreeNodeFlags_DefaultOpen)) {
    ImGui::Text("Reader: %s", st.readerState);
    ImGui::Text("Build: game %d / offsets %d", st.buildSeen, st.buildExpected);
    ImGui::Text("View matrix: %s", st.matrixState);
    ImGui::Text("Players read: %d, drawn: %d", st.playersRead, st.playersDrawn);
    if (st.stats)
      ImGui::Text("%.0f FPS  avg %.2f ms  last %.2f ms  max %.2f ms", st.stats->fps(), st.stats->avgMs(),
                  st.stats->lastMs(), st.stats->maxMs());
    if (st.lastMessage[0]) ImGui::TextWrapped("%s", st.lastMessage);
  }

  if (ImGui::CollapsingHeader("ESP elements", ImGuiTreeNodeFlags_DefaultOpen)) {
    ImGui::Checkbox("Box", &cfg.showBox);
    ImGui::Checkbox("Skeleton", &cfg.showSkeleton);
    ImGui::Checkbox("Health bar", &cfg.showHealthBar);
    ImGui::Checkbox("Name", &cfg.showName);
    ImGui::Checkbox("Distance", &cfg.showDistance);
    ImGui::Checkbox("Enemies only", &cfg.enemiesOnly);
    ImGui::Checkbox("Show local player", &cfg.showLocalPlayer);
    ImGui::Checkbox("Debug: label skeleton joints", &cfg.showJointLabels);
    ImGui::SliderFloat("Max distance (m, 0 = off)", &cfg.maxDistanceMeters, 0.0f, 500.0f, "%.0f");
  }

  if (ImGui::CollapsingHeader("Colors")) {
    ImGui::ColorEdit4("Box", cfg.boxColor.data(), ImGuiColorEditFlags_NoInputs);
    ImGui::ColorEdit4("Skeleton", cfg.skeletonColor.data(), ImGuiColorEditFlags_NoInputs);
    ImGui::ColorEdit4("Name", cfg.nameColor.data(), ImGuiColorEditFlags_NoInputs);
    ImGui::ColorEdit4("Distance", cfg.distanceColor.data(), ImGuiColorEditFlags_NoInputs);
    ImGui::ColorEdit4("Health full", cfg.healthFullColor.data(), ImGuiColorEditFlags_NoInputs);
    ImGui::ColorEdit4("Health low", cfg.healthLowColor.data(), ImGuiColorEditFlags_NoInputs);
  }

  if (ImGui::CollapsingHeader("Geometry")) {
    ImGui::SliderFloat("Line thickness", &cfg.lineThickness, 0.5f, 6.0f, "%.1f px");
    ImGui::SliderFloat("Box width / height", &cfg.boxWidthRatio, 0.25f, 1.0f, "%.2f");
    ImGui::SliderFloat("Head padding (units)", &cfg.boxTopPadding, 0.0f, 20.0f, "%.1f");
    ImGui::SliderFloat("Fallback height (units)", &cfg.fallbackHeight, 40.0f, 100.0f, "%.0f");
  }

  if (ImGui::CollapsingHeader("Performance & behaviour")) {
    ImGui::SliderInt("Overlay refresh (Hz)", &cfg.refreshHz, 15, 360);
    ImGui::SliderInt("Memory read rate (Hz)", &cfg.readHz, 10, 500);
    ImGui::TextDisabled("While aim is enabled the read rate is raised to at least 250 Hz.");
    ImGui::Checkbox("FPS / frame time on screen", &cfg.showStats);
    ImGui::Checkbox("Only draw while game is focused", &cfg.onlyWhenGameFocused);
  }
}
}  // namespace

MenuActions drawMenu(Config& cfg, const MenuStatus& st) {
  MenuActions act;
  ImGui::SetNextWindowSize(ImVec2(440, 640), ImGuiCond_FirstUseEver);
  ImGui::SetNextWindowPos(ImVec2(40, 40), ImGuiCond_FirstUseEver);
  if (!ImGui::Begin("cs2wall", nullptr, ImGuiWindowFlags_NoCollapse)) {
    ImGui::End();
    return act;
  }

  if (ImGui::BeginTabBar("cs2wall_tabs")) {
    if (ImGui::BeginTabItem("ESP")) {
      drawEspTab(cfg, st);
      ImGui::EndTabItem();
    }
    if (ImGui::BeginTabItem("Aim")) {
      if (st.aim) {
        const AimPanelActions a = drawAimPanel(cfg.aim, *st.aim);
        act.startCalibration = a.startCalibration;
        act.cancelCalibration = a.cancelCalibration;
      } else {
        ImGui::TextUnformatted("Aim module not running.");
      }
      ImGui::EndTabItem();
    }
    ImGui::EndTabBar();
  }

  ImGui::Separator();
  if (ImGui::Button("Save config")) act.save = true;
  ImGui::SameLine();
  if (ImGui::Button("Reset defaults")) act.resetDefaults = true;
  ImGui::SameLine();
  if (ImGui::Button("Exit")) act.exitApp = true;

  ImGui::End();
  cfg.clamp();
  return act;
}

}  // namespace cs2wall::ui
