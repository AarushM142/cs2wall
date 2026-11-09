#include "overlay/AimOverlay.h"

#include <cstdio>

#include "aim/AimMath.h"
#include "overlay/EspRenderer.h"

namespace cs2wall::esp {

namespace {
ImU32 circleColor(const aim::AimStatus& st) {
  using aim::AimState;
  switch (st.core.state) {
    case AimState::Track: return IM_COL32(80, 255, 80, 200);
    case AimState::Acquire:
    case AimState::Cooldown: return IM_COL32(255, 210, 60, 200);
    case AimState::Idle:
      return st.core.blocker == aim::Blocker::KeyUp || st.core.blocker == aim::Blocker::None
                 ? IM_COL32(255, 255, 255, 110)
                 : IM_COL32(255, 120, 80, 150);
    case AimState::Disabled: return IM_COL32(255, 80, 80, 150);
  }
  return IM_COL32(255, 255, 255, 110);
}
}  // namespace

void drawAimOverlay(ImDrawList* dl, const Config& cfg, const aim::AimStatus& st,
                    const std::array<float, 16>& raw, bool matrixOk, float w, float h) {
  if (!cfg.aim.enabled) return;
  const aim::AimPreset& preset = cfg.aim.activePreset();
  const ImU32 color = circleColor(st);

  if (cfg.aim.drawFovCircle && matrixOk) {
    float rawArr[16];
    for (int i = 0; i < 16; ++i) rawArr[i] = raw[static_cast<std::size_t>(i)];
    float radius = 0.0f;
    if (aim::fovCircleRadiusPixels(rawArr, w, preset.fovDegrees, radius))
      dl->AddCircle(ImVec2(w * 0.5f, h * 0.5f), radius, color, 128, 1.5f);
  }

  char line[200];
  std::snprintf(line, sizeof(line), "AIM %s | %s | %s", aim::toString(cfg.aim.mode), aim::toString(st.core.state),
                aim::toString(st.core.blocker));
  drawHud(dl, line, ImVec2(10.0f, 50.0f), color);
}

}  // namespace cs2wall::esp
