#pragma once
#include "aim/AimConfig.h"
#include "aim/AimController.h"

namespace cs2wall::ui {

struct AimPanelActions {
  bool startCalibration = false;
  bool cancelCalibration = false;
};

// Contents of the "Aim" tab. Edits `cfg` in place (the caller clamps) and reports button presses.
// Every value the module cannot know is shown as a gate row with its reason, not hidden.
AimPanelActions drawAimPanel(aim::AimConfig& cfg, const aim::AimStatus& status);

}  // namespace cs2wall::ui
