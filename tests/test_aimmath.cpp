// Unit checks for aim/AimMath: angle conventions, wrapping, FOV measure, counts conversion.
#include <cmath>
#include <cstdio>
#include <initializer_list>
#include <limits>

#include "aim/AimMath.h"
#include "math/WorldToScreen.h"

using namespace cs2wall::aim;

static int g_failed = 0;
#define CHECK(cond)                                         \
  do {                                                      \
    if (!(cond)) {                                          \
      std::printf("FAIL line %d: %s\n", __LINE__, #cond);   \
      ++g_failed;                                           \
    }                                                       \
  } while (0)

static bool near(float a, float b, float eps = 1e-3f) { return std::fabs(a - b) < eps; }

int main() {
  const float nan = std::numeric_limits<float>::quiet_NaN();
  const float inf = std::numeric_limits<float>::infinity();

  // --- yaw wrapping into (-180, 180] ---
  CHECK(near(normalizeYaw(190.f), -170.f));
  CHECK(near(normalizeYaw(-190.f), 170.f));
  CHECK(near(normalizeYaw(180.f), 180.f));
  CHECK(near(normalizeYaw(-180.f), 180.f));
  CHECK(near(normalizeYaw(360.f), 0.f));
  CHECK(near(normalizeYaw(-540.f), 180.f));
  CHECK(near(normalizeYaw(725.f), 5.f));
  CHECK(std::isnan(normalizeYaw(nan)));

  // --- validity of angles read from the game ---
  CHECK(validViewAngles({89.f, 179.9f}));
  CHECK(validViewAngles({-89.f, -180.f}));
  CHECK(!validViewAngles({90.5f, 0.f}));
  CHECK(!validViewAngles({0.f, 181.f}));
  CHECK(!validViewAngles({nan, 0.f}));
  CHECK(!validViewAngles({0.f, inf}));

  const Angles clamped = normalizeAngles({120.f, 200.f});
  CHECK(near(clamped.pitch, 89.f) && near(clamped.yaw, -160.f));

  // --- direction vectors (Source convention) ---
  glm::vec3 d = angleToDirection({0.f, 0.f});
  CHECK(near(d.x, 1.f) && near(d.y, 0.f) && near(d.z, 0.f));
  d = angleToDirection({0.f, 90.f});  // yaw 90 faces +Y
  CHECK(near(d.x, 0.f) && near(d.y, 1.f) && near(d.z, 0.f));
  d = angleToDirection({-90.f, 0.f});  // pitch -90 looks straight UP
  CHECK(near(d.z, 1.f));
  d = angleToDirection({45.f, 0.f});  // pitch +45 looks down
  CHECK(d.z < 0.f && near(d.x, std::sqrt(0.5f)) && near(d.z, -std::sqrt(0.5f)));

  // --- calcAngles ---
  Angles a;
  const glm::vec3 eye{0.f, 0.f, 0.f};
  CHECK(calcAngles(eye, {100.f, 0.f, 0.f}, a) && near(a.pitch, 0.f) && near(a.yaw, 0.f));
  CHECK(calcAngles(eye, {0.f, 100.f, 0.f}, a) && near(a.yaw, 90.f));
  CHECK(calcAngles(eye, {-100.f, 0.f, 0.f}, a) && near(std::fabs(a.yaw), 180.f));
  CHECK(calcAngles(eye, {0.f, -100.f, 0.f}, a) && near(a.yaw, -90.f));
  CHECK(calcAngles(eye, {100.f, 0.f, 100.f}, a) && near(a.pitch, -45.f));  // above => pitch negative
  CHECK(calcAngles(eye, {100.f, 0.f, -100.f}, a) && near(a.pitch, 45.f));  // below => pitch positive
  CHECK(calcAngles({10.f, 20.f, 30.f}, {10.f, 20.f, 130.f}, a) && near(a.pitch, -90.f));  // straight up
  CHECK(!calcAngles(eye, eye, a));
  CHECK(!calcAngles(eye, {nan, 0.f, 0.f}, a));
  CHECK(!calcAngles({inf, 0.f, 0.f}, eye, a));

  // Round trip: direction of calcAngles points at the target.
  const glm::vec3 target{123.f, -45.f, 67.f};
  CHECK(calcAngles(eye, target, a));
  const glm::vec3 dir = angleToDirection(a);
  const glm::vec3 want = glm::normalize(target - eye);
  CHECK(near(dir.x, want.x, 1e-4f) && near(dir.y, want.y, 1e-4f) && near(dir.z, want.z, 1e-4f));

  // --- deltas wrap the short way round ---
  Angles dl = deltaAngles({0.f, 170.f}, {0.f, -170.f});
  CHECK(near(dl.yaw, 20.f));
  dl = deltaAngles({0.f, -170.f}, {0.f, 170.f});
  CHECK(near(dl.yaw, -20.f));
  dl = deltaAngles({-10.f, 0.f}, {20.f, 0.f});
  CHECK(near(dl.pitch, 30.f) && near(dl.yaw, 0.f));

  // --- angular distance: true angle, symmetric, stable when tiny ---
  CHECK(near(angularDistance({0.f, 0.f}, {0.f, 90.f}), 90.f));
  CHECK(near(angularDistance({0.f, 179.f}, {0.f, -179.f}), 2.f, 1e-2f));
  CHECK(near(angularDistance({-89.f, 0.f}, {89.f, 0.f}), 178.f, 1e-2f));
  CHECK(near(angularDistance({0.f, 0.f}, {0.f, 180.f}), 180.f));
  CHECK(near(angularDistance({10.f, 20.f}, {30.f, 50.f}), angularDistance({30.f, 50.f}, {10.f, 20.f})));
  CHECK(near(angularDistance({0.f, 0.f}, {0.f, 0.001f}), 0.001f, 1e-4f));
  // 1 degree of yaw at pitch 80 is a much smaller true angle than 1 degree at pitch 0.
  CHECK(angularDistance({80.f, 0.f}, {80.f, 1.f}) < 0.2f);

  // --- FOV (cone half-angle) ---
  const Angles view{0.f, 0.f};
  const glm::vec3 at3deg{std::cos(3.f * 3.14159265f / 180.f) * 1000.f, std::sin(3.f * 3.14159265f / 180.f) * 1000.f, 0.f};
  float deg = 0.f;
  CHECK(angleToTarget(view, eye, at3deg, deg) && near(deg, 3.f, 1e-2f));
  CHECK(inFov(view, eye, at3deg, 5.f));
  CHECK(!inFov(view, eye, at3deg, 2.f));
  CHECK(!inFov(view, eye, eye, 180.f));                 // degenerate target
  CHECK(!inFov({nan, 0.f}, eye, at3deg, 180.f));         // bad view angles

  // --- camera angles and FOV circle from a row-major view-projection matrix ---
  {
    // Camera at the origin looking along yaw/pitch (forward f, right r = f x up, up u), horizontal FOV hfov.
    auto makeMatrix = [](Angles look, float hfovDeg, float (&m)[16]) {
      const glm::vec3 f = angleToDirection(look);
      const glm::vec3 r = glm::normalize(glm::cross(f, glm::vec3(0.f, 0.f, 1.f)));
      const glm::vec3 u = glm::cross(r, f);
      const float focal = 1.0f / std::tan(hfovDeg * 3.14159265f / 360.0f);
      const float row0[4] = {focal * r.x, focal * r.y, focal * r.z, 0.f};
      const float row1[4] = {focal * u.x, focal * u.y, focal * u.z, 0.f};
      const float row2[4] = {1.0001f * f.x, 1.0001f * f.y, 1.0001f * f.z, -0.1f};
      const float row3[4] = {f.x, f.y, f.z, 0.f};
      for (int i = 0; i < 4; ++i) {
        m[i] = row0[i];
        m[4 + i] = row1[i];
        m[8 + i] = row2[i];
        m[12 + i] = row3[i];
      }
    };
    float m[16];
    Angles cam;
    for (Angles look : {Angles{0.f, 0.f}, Angles{0.f, -90.f}, Angles{-30.f, 135.f}, Angles{60.f, -170.f}}) {
      makeMatrix(look, 90.0f, m);
      CHECK(cameraAnglesFromMatrix(m, cam) && near(cam.pitch, look.pitch, 1e-2f) &&
            near(normalizeYaw(cam.yaw - look.yaw), 0.f, 1e-2f));
    }
    // A forward vector that is not unit length is refused.
    makeMatrix({0.f, 0.f}, 90.0f, m);
    m[12] = 2.0f;
    CHECK(!cameraAnglesFromMatrix(m, cam));
    makeMatrix({0.f, 0.f}, 90.0f, m);
    m[13] = nan;
    CHECK(!cameraAnglesFromMatrix(m, cam));

    // Circle radius: hfov 90 => focal 1 => 960 * tan(30) px on a 1920 wide screen.
    float radius = 0.f;
    makeMatrix({10.f, 33.f}, 90.0f, m);  // orientation must not matter
    CHECK(fovCircleRadiusPixels(m, 1920.f, 30.f, radius) && near(radius, 960.f * std::tan(30.f * 3.14159265f / 180.f), 0.5f));
    makeMatrix({0.f, 0.f}, 100.0f, m);   // hfov 100 => focal 1/tan(50)
    CHECK(fovCircleRadiusPixels(m, 1920.f, 10.f, radius) &&
          near(radius, 960.f / std::tan(50.f * 3.14159265f / 180.f) * std::tan(10.f * 3.14159265f / 180.f), 0.5f));
    CHECK(!fovCircleRadiusPixels(m, 1920.f, 0.f, radius));
    CHECK(!fovCircleRadiusPixels(m, 1920.f, 85.f, radius));
    CHECK(!fovCircleRadiusPixels(m, 0.f, 10.f, radius));
    CHECK(!fovCircleRadiusPixels(m, 1920.f, nan, radius));
    for (float& v : m) v = 0.f;
    CHECK(!fovCircleRadiusPixels(m, 1920.f, 10.f, radius));

    // The radius agrees with the projection the ESP uses: a point FOV degrees off-axis lands that far
    // from the screen centre.
    makeMatrix({0.f, 0.f}, 100.0f, m);
    const float offAxis = 10.0f * 3.14159265f / 180.0f;
    const glm::vec3 p{std::cos(offAxis) * 100.f, -std::sin(offAxis) * 100.f, 0.f};  // 10 deg to the right (-Y)
    const glm::vec4 clip = cs2wall::math::matrixFromRowMajor(m) * glm::vec4(p, 1.f);
    const float px = clip.x / clip.w * 960.f;
    CHECK(fovCircleRadiusPixels(m, 1920.f, 10.f, radius) && near(std::fabs(px), radius, 0.5f));
  }

  // --- counts conversion: scale comes from calibration, signs are data ---
  MouseScale scale{-0.022f, 0.022f};  // example numbers only; real ones are measured
  CHECK(scale.valid());
  const MouseScale uncalibrated{};
  const MouseScale zeroYaw{0.f, 0.022f};
  const MouseScale nanYaw{nan, 0.022f};
  CHECK(!uncalibrated.valid());
  CHECK(!zeroYaw.valid());
  CHECK(!nanYaw.valid());
  float dx = 0.f, dy = 0.f;
  CHECK(anglesToCounts({0.44f, 1.1f}, scale, dx, dy));  // +pitch, +yaw
  CHECK(near(dx, -50.f, 1e-2f) && near(dy, 20.f, 1e-2f));
  CHECK(!anglesToCounts({1.f, 1.f}, uncalibrated, dx, dy));
  CHECK(!anglesToCounts({nan, 1.f}, scale, dx, dy));

  // --- remainder accumulation never loses counts ---
  CountAccumulator acc;
  int wx = 0, wy = 0, totalX = 0, totalY = 0;
  for (int i = 0; i < 5; ++i) {  // 5 x 0.4 = 2.0 counts
    acc.add(0.4f, -0.4f, wx, wy);
    totalX += wx;
    totalY += wy;
  }
  CHECK(totalX == 2 && totalY == -2);
  CHECK(near(acc.remainderX, 0.f, 1e-4f) && near(acc.remainderY, 0.f, 1e-4f));
  acc.reset();
  acc.add(-0.4f, 0.f, wx, wy);
  CHECK(wx == 0 && wy == 0);
  acc.add(-0.4f, 0.f, wx, wy);
  acc.add(-0.4f, 0.f, wx, wy);
  CHECK(wx == -1 && near(acc.remainderX, -0.2f, 1e-4f));
  acc.reset();
  acc.add(1e9f, -1e9f, wx, wy);  // clamped, excess stays queued
  CHECK(wx == CountAccumulator::kMaxCountsPerCall && wy == -CountAccumulator::kMaxCountsPerCall);
  acc.reset();
  acc.add(nan, inf, wx, wy);  // non-finite input is ignored
  CHECK(wx == 0 && wy == 0 && acc.remainderX == 0.f && acc.remainderY == 0.f);

  if (g_failed == 0) std::printf("all aimmath checks passed\n");
  return g_failed == 0 ? 0 : 1;
}
