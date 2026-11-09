#pragma once
#include "core/Entity.h"

namespace cs2wall {

struct FilterSettings {
  bool enemiesOnly = true;
  bool showLocalPlayer = false;
  float maxDistanceUnits = 0.0f;  // 0 = no limit
};

enum class FilterReason { Pass, Invalid, Dead, Dormant, Local, Friendly, TooFar };

// Decides whether a snapshot is drawn. `localOrigin` is only used when hasLocalOrigin is true.
// Source engine constant: lifeState 0 is LIFE_ALIVE.
FilterReason classify(const EntitySnapshot& e, bool hasLocalTeam, int localTeam, bool hasLocalOrigin,
                      const glm::vec3& localOrigin, const FilterSettings& settings);

}  // namespace cs2wall
