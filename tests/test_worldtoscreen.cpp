// Checks the projection math without a game or a window.
// Builds a known row-major matrix by hand (as the game would store it), then verifies
// known points, behind-camera, off-screen and invalid inputs.
#include <cmath>
#include <cstdio>
#include <limits>

#include "math/WorldToScreen.h"

using namespace cs2wall::math;

static int g_failed = 0;
#define CHECK(cond)                                                      \
  do {                                                                   \
    if (!(cond)) {                                                       \
      std::printf("FAIL line %d: %s\n", __LINE__, #cond);                \
      ++g_failed;                                                        \
    }                                                                    \
  } while (0)

static bool near(float a, float b, float eps = 0.01f) { return std::fabs(a - b) < eps; }

int main() {
  // Camera at origin looking down +X, +Z up, +Y to the left (Source convention).
  // Hand-built row-major matrix: focal f = 1 (90 degree FOV, aspect 1).
  //   clip.x = -Y          (left of camera = +Y => screen left => ndc.x negative)
  //   clip.y =  Z
  //   clip.z =  X - 1      (depth row with an offset, like a real projection; keeps M invertible)
  //   clip.w =  X          (depth along forward axis)
  const float rowMajor[16] = {
      0.f, -1.f, 0.f, 0.f,   //
      0.f, 0.f,  1.f, 0.f,   //
      1.f, 0.f,  0.f, -1.f,  //
      1.f, 0.f,  0.f, 0.f,   //
  };
  const glm::mat4 vp = matrixFromRowMajor(rowMajor);
  const Viewport vpt{1920.f, 1080.f};
  glm::vec2 s{-1.f, -1.f};

  CHECK(validateMatrix(vp) == MatrixStatus::Ok);

  // Straight ahead: centre of the screen.
  CHECK(worldToScreen(vp, {10.f, 0.f, 0.f}, vpt, s) == ProjectResult::Ok);
  CHECK(near(s.x, 960.f) && near(s.y, 540.f));

  // 5 units up at depth 10 => ndc.y = 0.5 => sy = (1-0.5)/2*1080 = 270 (above centre).
  CHECK(worldToScreen(vp, {10.f, 0.f, 5.f}, vpt, s) == ProjectResult::Ok);
  CHECK(near(s.x, 960.f) && near(s.y, 270.f));

  // 5 units to the left (+Y) at depth 10 => ndc.x = -0.5 => sx = 480.
  CHECK(worldToScreen(vp, {10.f, 5.f, 0.f}, vpt, s) == ProjectResult::Ok);
  CHECK(near(s.x, 480.f) && near(s.y, 540.f));

  // Behind the camera, and exactly on the camera plane.
  s = {-7.f, -7.f};
  CHECK(worldToScreen(vp, {-10.f, 0.f, 0.f}, vpt, s) == ProjectResult::BehindCamera);
  CHECK(worldToScreen(vp, {0.f, 3.f, 0.f}, vpt, s) == ProjectResult::BehindCamera);
  CHECK(near(s.x, -7.f) && near(s.y, -7.f));  // untouched on rejection

  // Off screen: finite coordinates are reported, flagged OffScreen; margin rescues near-edge.
  CHECK(worldToScreen(vp, {10.f, -30.f, 0.f}, vpt, s) == ProjectResult::OffScreen);
  CHECK(s.x > vpt.width);
  CHECK(worldToScreen(vp, {10.f, -10.5f, 0.f}, vpt, s, 100.f) == ProjectResult::Ok);

  // Invalid inputs.
  const float nan = std::numeric_limits<float>::quiet_NaN();
  const float inf = std::numeric_limits<float>::infinity();
  CHECK(worldToScreen(vp, {nan, 0.f, 0.f}, vpt, s) == ProjectResult::NonFinite);
  CHECK(worldToScreen(vp, {10.f, inf, 0.f}, vpt, s) == ProjectResult::NonFinite);
  CHECK(worldToScreen(vp, {10.f, 0.f, 0.f}, Viewport{0.f, 1080.f}, s) == ProjectResult::NonFinite);

  // Matrix validation.
  float bad[16] = {};
  CHECK(validateMatrix(matrixFromRowMajor(bad)) == MatrixStatus::AllZero);
  bad[0] = nan;
  CHECK(validateMatrix(matrixFromRowMajor(bad)) == MatrixStatus::NonFinite);
  float noW[16] = {1.f, 0.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 0.f, 0.f};
  CHECK(validateMatrix(matrixFromRowMajor(noW)) == MatrixStatus::DegenerateW);
  float singular[16] = {1.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 0.f, 1.f};
  CHECK(validateMatrix(matrixFromRowMajor(singular)) == MatrixStatus::Singular);

  // Row-major conversion: translation lives in the 4th float of each row.
  const float trans[16] = {1.f, 0.f, 0.f, 5.f, 0.f, 1.f, 0.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 0.f, 1.f};
  const glm::vec4 moved = matrixFromRowMajor(trans) * glm::vec4(1.f, 2.f, 3.f, 1.f);
  CHECK(near(moved.x, 6.f) && near(moved.y, 2.f) && near(moved.z, 3.f));

  if (g_failed == 0) std::printf("all worldtoscreen checks passed\n");
  return g_failed == 0 ? 0 : 1;
}
