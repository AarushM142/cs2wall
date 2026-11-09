#include "entities/EntityManager.h"

#include <chrono>

namespace cs2wall {

namespace {
constexpr auto kMaxFrameAge = std::chrono::milliseconds(500);
}

void EntityManager::update(const EntityBuffer& buffer, const FilterSettings& settings) {
  if (buffer.fetch(frame_, lastSeq_)) {
    float raw[16];
    for (int i = 0; i < 16; ++i) raw[i] = frame_.viewMatrixRaw[i];
    viewProj_ = math::matrixFromRowMajor(raw);
    matrixStatus_ = frame_.attached ? math::validateMatrix(viewProj_) : math::MatrixStatus::AllZero;

    hasLocalOrigin_ = false;
    for (int i = 0; i < frame_.count; ++i) {
      if (frame_.players[i].isLocal) {
        localOrigin_ = frame_.players[i].origin;
        hasLocalOrigin_ = true;
        break;
      }
    }
  }

  const bool fresh = (std::chrono::steady_clock::now() - frame_.stamp) < kMaxFrameAge;
  active_ = frame_.attached && fresh && matrixStatus_ == math::MatrixStatus::Ok;

  visibleCount_ = 0;
  if (!active_) return;
  for (int i = 0; i < frame_.count; ++i) {
    if (classify(frame_.players[i], frame_.hasLocal, frame_.localTeam, hasLocalOrigin_, localOrigin_,
                 settings) == FilterReason::Pass)
      visibleIdx_[visibleCount_++] = static_cast<std::uint8_t>(i);
  }
}

}  // namespace cs2wall
