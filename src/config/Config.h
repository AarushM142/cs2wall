#pragma once
#include <array>
#include <filesystem>
#include <string>

#include "aim/AimConfig.h"

namespace cs2wall {

using Color = std::array<float, 4>;  // RGBA, 0..1

struct Config {
  // --- ESP elements ---
  bool showBox = true;
  bool showSkeleton = true;
  bool showHealthBar = true;
  bool showName = true;
  bool showDistance = true;
  bool showJointLabels = false;  // debug: label each skeleton joint so the bone indices can be checked
  bool enemiesOnly = true;       // hide teammates (same team as the local player)
  bool showLocalPlayer = false;

  // --- colors ---
  Color boxColor{1.00f, 0.25f, 0.25f, 1.0f};
  Color skeletonColor{1.00f, 1.00f, 1.00f, 1.0f};
  Color nameColor{1.00f, 1.00f, 1.00f, 1.0f};
  Color distanceColor{0.70f, 0.85f, 1.00f, 1.0f};
  Color healthFullColor{0.20f, 1.00f, 0.20f, 1.0f};
  Color healthLowColor{1.00f, 0.15f, 0.15f, 1.0f};

  // --- geometry ---
  float lineThickness = 1.5f;     // pixels, box and skeleton
  float boxWidthRatio = 0.50f;    // box width / box height
  float boxTopPadding = 8.0f;     // world units added above the eye position (head top)
  float fallbackHeight = 72.0f;   // world units, used when m_vecViewOffset is unreadable
  float maxDistanceMeters = 0.0f; // 0 = unlimited (this is a real "off", not "unset")

  // --- performance ---
  int refreshHz = 144;  // overlay frame cap, 15..360
  int readHz = 120;     // memory read rate, 10..500

  // --- behaviour ---
  bool showStats = true;           // FPS / frame time
  bool onlyWhenGameFocused = true; // hide the overlay when cs2 is not the foreground window
  int menuVirtualKey = 0x2D;       // VK_INSERT

  // --- aim module (all of it off until enabled AND every gate is open, see aim/AimController) ---
  aim::AimConfig aim;

  void clamp();

  // Missing keys keep their defaults. Returns false with `error` if the file exists but is
  // unreadable/invalid (the object is left at defaults and the file is not touched).
  static bool load(const std::filesystem::path& path, Config& out, std::string& error);
  bool save(const std::filesystem::path& path, std::string& error) const;
};

}  // namespace cs2wall
