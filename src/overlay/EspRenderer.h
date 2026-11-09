#pragma once
#include <imgui.h>

#include "config/Config.h"
#include "entities/EntityManager.h"

namespace cs2wall::esp {

// Draws box / skeleton / health bar / name / distance for every visible entity into `dl`.
// Screen size is the overlay (= game client area) size in pixels. Allocation-free per frame.
void drawPlayers(ImDrawList* dl, const EntityManager& entities, const Config& cfg, float screenW, float screenH);

// Small text block (FPS, status) with a drop shadow.
void drawHud(ImDrawList* dl, const char* text, ImVec2 pos, ImU32 color);

}  // namespace cs2wall::esp
