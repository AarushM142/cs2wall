#include "entities/EntityFilter.h"

#include <cmath>

namespace cs2wall {

namespace {
constexpr std::uint8_t kLifeAlive = 0;  // Source SDK lifeState_t::LIFE_ALIVE
constexpr int kMaxSaneHealth = 10000;
}  // namespace

FilterReason classify(const EntitySnapshot& e, bool hasLocalTeam, int localTeam, bool hasLocalOrigin,
                      const glm::vec3& localOrigin, const FilterSettings& s) {
  if (!std::isfinite(e.origin.x) || !std::isfinite(e.origin.y) || !std::isfinite(e.origin.z) ||
      e.health > kMaxSaneHealth)
    return FilterReason::Invalid;
  if (e.isLocal && !s.showLocalPlayer) return FilterReason::Local;
  if (e.health <= 0 || e.lifeState != kLifeAlive) return FilterReason::Dead;
  if (e.dormant) return FilterReason::Dormant;
  if (s.enemiesOnly && hasLocalTeam && !e.isLocal && e.team == localTeam) return FilterReason::Friendly;
  if (s.maxDistanceUnits > 0.0f && hasLocalOrigin &&
      glm::distance(e.origin, localOrigin) > s.maxDistanceUnits)
    return FilterReason::TooFar;
  return FilterReason::Pass;
}

}  // namespace cs2wall
