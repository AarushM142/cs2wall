#include "overlay/EspRenderer.h"

#include <algorithm>
#include <array>
#include <cstdio>

#include "math/WorldToScreen.h"

namespace cs2wall::esp {

namespace {
ImU32 toU32(const Color& c) { return ImGui::ColorConvertFloat4ToU32(ImVec4(c[0], c[1], c[2], c[3])); }

void shadowText(ImDrawList* dl, ImVec2 pos, ImU32 col, const char* text) {
  dl->AddText(ImVec2(pos.x + 1.0f, pos.y + 1.0f), IM_COL32(0, 0, 0, 220), text);
  dl->AddText(pos, col, text);
}

bool project(const glm::mat4& vp, const glm::vec3& p, math::Viewport vpt, ImVec2& out) {
  glm::vec2 s;
  const auto r = math::worldToScreen(vp, p, vpt, s);
  if (r != math::ProjectResult::Ok && r != math::ProjectResult::OffScreen) return false;
  out = ImVec2(s.x, s.y);
  return true;
}

void drawSkeleton(ImDrawList* dl, const EntitySnapshot& e, const glm::mat4& vp, math::Viewport vpt, const Config& cfg) {
  std::array<ImVec2, kJointCount> pts;
  std::array<bool, kJointCount> ok{};
  for (int j = 0; j < kJointCount; ++j) ok[j] = project(vp, e.joints[j], vpt, pts[j]);

  const ImU32 col = toU32(cfg.skeletonColor);
  const ImU32 outline = IM_COL32(0, 0, 0, 160);
  if (cfg.showSkeleton) {
    for (const auto& link : kSkeletonLinks) {
      const int a = static_cast<int>(link[0]);
      const int b = static_cast<int>(link[1]);
      if (!ok[a] || !ok[b]) continue;
      dl->AddLine(pts[a], pts[b], outline, cfg.lineThickness + 1.5f);
      dl->AddLine(pts[a], pts[b], col, cfg.lineThickness);
    }
  }
  if (cfg.showJointLabels) {
    for (int j = 0; j < kJointCount; ++j)
      if (ok[j]) shadowText(dl, pts[j], IM_COL32(255, 255, 0, 255), jointName(static_cast<Joint>(j)));
  }
}

void drawPlayer(ImDrawList* dl, const EntitySnapshot& e, const EntityManager& em, const Config& cfg,
                math::Viewport vpt) {
  const glm::mat4& vp = em.viewProj();

  // Box spans from the feet to the top of the head. The top uses the real eye offset when it was
  // readable; otherwise a fixed fallback height.
  const float topHeight = e.viewOffset.z > 0.0f ? e.viewOffset.z + cfg.boxTopPadding : cfg.fallbackHeight;
  ImVec2 feet, top;
  if (!project(vp, e.origin, vpt, feet) || !project(vp, e.origin + glm::vec3(0.0f, 0.0f, topHeight), vpt, top)) return;

  const float boxH = feet.y - top.y;
  if (!(boxH > 1.0f) || boxH > vpt.height * 4.0f) return;
  const float boxW = boxH * cfg.boxWidthRatio;
  const float cx = (feet.x + top.x) * 0.5f;
  const float x0 = cx - boxW * 0.5f, x1 = cx + boxW * 0.5f;
  const float y0 = top.y, y1 = feet.y;
  if (x1 < 0.0f || x0 > vpt.width || y1 < 0.0f || y0 > vpt.height) return;

  if (cfg.showBox) {
    dl->AddRect(ImVec2(x0, y0), ImVec2(x1, y1), IM_COL32(0, 0, 0, 200), 0.0f, 0, cfg.lineThickness + 2.0f);
    dl->AddRect(ImVec2(x0, y0), ImVec2(x1, y1), toU32(cfg.boxColor), 0.0f, 0, cfg.lineThickness);
  }

  if (cfg.showHealthBar) {
    const float t = std::clamp(static_cast<float>(e.health) / 100.0f, 0.0f, 1.0f);
    const float bx = x0 - 6.0f;
    dl->AddRectFilled(ImVec2(bx - 1.0f, y0 - 1.0f), ImVec2(bx + 4.0f, y1 + 1.0f), IM_COL32(0, 0, 0, 170));
    ImVec4 lo = ImVec4(cfg.healthLowColor[0], cfg.healthLowColor[1], cfg.healthLowColor[2], cfg.healthLowColor[3]);
    ImVec4 hi = ImVec4(cfg.healthFullColor[0], cfg.healthFullColor[1], cfg.healthFullColor[2], cfg.healthFullColor[3]);
    const ImVec4 mix(lo.x + (hi.x - lo.x) * t, lo.y + (hi.y - lo.y) * t, lo.z + (hi.z - lo.z) * t,
                     lo.w + (hi.w - lo.w) * t);
    dl->AddRectFilled(ImVec2(bx, y1 - boxH * t), ImVec2(bx + 3.0f, y1), ImGui::ColorConvertFloat4ToU32(mix));
  }

  if (cfg.showName && e.name[0]) {
    const ImVec2 sz = ImGui::CalcTextSize(e.name);
    shadowText(dl, ImVec2(cx - sz.x * 0.5f, y0 - sz.y - 2.0f), toU32(cfg.nameColor), e.name);
  }

  if (cfg.showDistance && em.hasLocalOrigin()) {
    char buf[24];
    std::snprintf(buf, sizeof(buf), "%.0fm", glm::distance(e.origin, em.localOrigin()) * kUnitsToMeters);
    const ImVec2 sz = ImGui::CalcTextSize(buf);
    shadowText(dl, ImVec2(cx - sz.x * 0.5f, y1 + 2.0f), toU32(cfg.distanceColor), buf);
  }

  if ((cfg.showSkeleton || cfg.showJointLabels) && e.hasJoints) drawSkeleton(dl, e, vp, vpt, cfg);
}
}  // namespace

void drawPlayers(ImDrawList* dl, const EntityManager& entities, const Config& cfg, float screenW, float screenH) {
  const math::Viewport vpt{screenW, screenH};
  for (int i = 0; i < entities.visibleCount(); ++i) drawPlayer(dl, entities.visible(i), entities, cfg, vpt);
}

void drawHud(ImDrawList* dl, const char* text, ImVec2 pos, ImU32 color) { shadowText(dl, pos, color, text); }

}  // namespace cs2wall::esp
