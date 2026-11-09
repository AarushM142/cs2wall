#pragma once
#include "aim/AimController.h"
#include "config/Config.h"
#include "core/FrameTiming.h"

namespace cs2wall::ui {

struct MenuStatus {
  const aim::AimStatus* aim = nullptr;  // latest aim-thread status for the Aim tab
  const char* readerState = "";
  const char* matrixState = "";
  int buildSeen = 0;
  int buildExpected = 0;
  int playersRead = 0;
  int playersDrawn = 0;
  const FrameStats* stats = nullptr;
  const char* lastMessage = "";
};

struct MenuActions {
  bool save = false;
  bool resetDefaults = false;
  bool exitApp = false;
  bool startCalibration = false;
  bool cancelCalibration = false;
};

// Draws the settings window. Edits `cfg` in place and reports button presses.
MenuActions drawMenu(Config& cfg, const MenuStatus& status);

}  // namespace cs2wall::ui
