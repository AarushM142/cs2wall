#pragma once
#include <glm/glm.hpp>

// World-to-screen projection.
//
// Conventions (all stated here once, nothing else in the project repeats them):
//  * World space is Source 2: +Z up, units are inches, right-handed.
//  * The game stores its view-projection matrix as 16 floats in ROW-major order,
//    meaning the first four floats are the first matrix row. A point is projected as
//        clip.x = m[0]*X  + m[1]*Y  + m[2]*Z  + m[3]
//        clip.y = m[4]*X  + m[5]*Y  + m[6]*Z  + m[7]
//        clip.w = m[12]*X + m[13]*Y + m[14]*Z + m[15]
//    matrixFromRowMajor() converts that into a glm::mat4 (column-major storage) such that
//    `clip = M * vec4(world, 1)` holds with GLM's operators.
//  * Screen space is in pixels, origin top-left, +Y down.
//
// Math, step by step:
//  1. Homogeneous point p = (X, Y, Z, 1).
//  2. Clip space c = M * p. M = Projection * View, so c.w equals the point's depth along
//     the camera's forward axis (for a standard perspective projection).
//  3. Behind-camera test: c.w <= epsilon means the point is on or behind the camera plane.
//     Dividing by such a w flips or explodes the result, so it is rejected before the divide.
//  4. Perspective division: ndc = c.xyz / c.w. Visible points land in x,y in [-1, 1].
//  5. Viewport mapping: sx = (ndc.x + 1)/2 * width ; sy = (1 - ndc.y)/2 * height.
//     The (1 - ndc.y) term flips Y because NDC +Y is up but screen +Y is down.
//  6. Non-finite inputs or outputs are rejected; a finite point outside the screen
//     rectangle (plus margin) is reported as OffScreen with its coordinates still filled in.
namespace cs2wall::math {

struct Viewport {
  float width = 0.0f;
  float height = 0.0f;
};

enum class MatrixStatus {
  Ok,
  NonFinite,       // contains NaN or infinity
  AllZero,         // uninitialised read
  DegenerateW,     // clip.w row is zero: nothing could ever project
  Singular,        // determinant is zero: projection collapses space
};

enum class ProjectResult {
  Ok,
  BehindCamera,
  NonFinite,
  OffScreen,
};

glm::mat4 matrixFromRowMajor(const float (&rowMajor)[16]);

MatrixStatus validateMatrix(const glm::mat4& viewProj);
const char* toString(MatrixStatus status);

// `out` is filled for Ok and OffScreen. For BehindCamera and NonFinite it is left untouched.
// `offscreenMargin` (pixels) lets points slightly outside the screen still count as Ok.
ProjectResult worldToScreen(const glm::mat4& viewProj, const glm::vec3& world,
                            Viewport viewport, glm::vec2& out, float offscreenMargin = 0.0f);

}  // namespace cs2wall::math
