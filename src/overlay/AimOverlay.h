#pragma once
#include <array>

#include <imgui.h>

#include "aim/AimController.h"
#include "config/Config.h"

namespace cs2wall::esp {

// FOV circle around the screen centre plus a one-line aim status. Draws nothing while aim is
// disabled in the config. The circle radius comes from the game's own view-projection matrix
// (pixels per tangent = width/2 * |row0.xyz|), so no FOV value is assumed; it is skipped when the
// matrix is not valid or the preset FOV is 85 degrees or wider.
void drawAimOverlay(ImDrawList* dl, const Config& cfg, const aim::AimStatus& status,
                    const std::array<float, 16>& viewMatrixRaw, bool matrixOk, float screenW, float screenH);

}  // namespace cs2wall::esp
