#pragma once
#include <array>
#include <cstdint>

#include <glm/glm.hpp>

#include "core/Entity.h"
#include "core/EntityBuffer.h"
#include "entities/EntityFilter.h"
#include "math/WorldToScreen.h"

namespace cs2wall {

// Render-thread view of the world: holds the newest Frame, the validated view-projection
// matrix and the list of entities that survived filtering.
class EntityManager {
 public:
  // Pulls a newer frame if one exists, then re-applies the filter (cheap: <= 64 entries).
  void update(const EntityBuffer& buffer, const FilterSettings& settings);

  bool active() const { return active_; }  // attached, fresh and has a usable matrix
  bool attached() const { return frame_.attached; }
  const glm::mat4& viewProj() const { return viewProj_; }
  const std::array<float, 16>& viewMatrixRaw() const { return frame_.viewMatrixRaw; }  // row-major, as the game stores it
  math::MatrixStatus matrixStatus() const { return matrixStatus_; }

  int visibleCount() const { return visibleCount_; }
  const EntitySnapshot& visible(int i) const { return frame_.players[visibleIdx_[i]]; }
  int playerCount() const { return frame_.count; }

  bool hasLocalOrigin() const { return hasLocalOrigin_; }
  const glm::vec3& localOrigin() const { return localOrigin_; }

 private:
  Frame frame_{};
  std::uint64_t lastSeq_ = 0;
  glm::mat4 viewProj_{1.0f};
  math::MatrixStatus matrixStatus_ = math::MatrixStatus::AllZero;
  std::array<std::uint8_t, kMaxPlayers> visibleIdx_{};
  int visibleCount_ = 0;
  bool active_ = false;
  bool hasLocalOrigin_ = false;
  glm::vec3 localOrigin_{};
};

}  // namespace cs2wall
