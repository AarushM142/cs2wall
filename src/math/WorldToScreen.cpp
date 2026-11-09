#include "math/WorldToScreen.h"

#include <cmath>

namespace cs2wall::math {

namespace {
constexpr float kMinClipW = 0.001f;  // clip.w at or below this is "behind the camera"

bool finite(float v) { return std::isfinite(v); }
}  // namespace

glm::mat4 matrixFromRowMajor(const float (&m)[16]) {
  // glm::make_mat4 style fill is column-major, so build columns from the row-major source.
  glm::mat4 out;
  for (int row = 0; row < 4; ++row)
    for (int col = 0; col < 4; ++col) out[col][row] = m[row * 4 + col];
  return out;
}

MatrixStatus validateMatrix(const glm::mat4& vp) {
  bool allZero = true;
  for (int c = 0; c < 4; ++c) {
    for (int r = 0; r < 4; ++r) {
      const float v = vp[c][r];
      if (!finite(v)) return MatrixStatus::NonFinite;
      if (v != 0.0f) allZero = false;
    }
  }
  if (allZero) return MatrixStatus::AllZero;
  // Row 3 of the matrix (vp[col][3]) produces clip.w.
  if (vp[0][3] == 0.0f && vp[1][3] == 0.0f && vp[2][3] == 0.0f && vp[3][3] == 0.0f)
    return MatrixStatus::DegenerateW;
  const float det = glm::determinant(vp);
  if (!finite(det) || det == 0.0f) return MatrixStatus::Singular;
  return MatrixStatus::Ok;
}

const char* toString(MatrixStatus s) {
  switch (s) {
    case MatrixStatus::Ok: return "ok";
    case MatrixStatus::NonFinite: return "contains NaN/Inf";
    case MatrixStatus::AllZero: return "all zero";
    case MatrixStatus::DegenerateW: return "clip.w row is zero";
    case MatrixStatus::Singular: return "singular (determinant 0)";
  }
  return "unknown";
}

ProjectResult worldToScreen(const glm::mat4& vp, const glm::vec3& world, Viewport viewport,
                            glm::vec2& out, float margin) {
  if (!finite(world.x) || !finite(world.y) || !finite(world.z)) return ProjectResult::NonFinite;
  if (!(viewport.width > 0.0f) || !(viewport.height > 0.0f)) return ProjectResult::NonFinite;

  const glm::vec4 clip = vp * glm::vec4(world, 1.0f);
  if (!finite(clip.x) || !finite(clip.y) || !finite(clip.w)) return ProjectResult::NonFinite;
  if (clip.w <= kMinClipW) return ProjectResult::BehindCamera;

  const float invW = 1.0f / clip.w;
  const float ndcX = clip.x * invW;
  const float ndcY = clip.y * invW;

  const float sx = (ndcX + 1.0f) * 0.5f * viewport.width;
  const float sy = (1.0f - ndcY) * 0.5f * viewport.height;
  if (!finite(sx) || !finite(sy)) return ProjectResult::NonFinite;

  out = {sx, sy};
  const bool inside = sx >= -margin && sx <= viewport.width + margin && sy >= -margin &&
                      sy <= viewport.height + margin;
  return inside ? ProjectResult::Ok : ProjectResult::OffScreen;
}

}  // namespace cs2wall::math
