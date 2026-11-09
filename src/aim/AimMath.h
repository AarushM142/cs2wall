#pragma once
#include <glm/glm.hpp>

// Pure aim math: no Win32, no game access, no I/O. Everything is unit-tested without the game.
//
// Conventions (stated once, used by every function here):
//  * World space: Source 2. +Z is up, right-handed, units are game units.
//  * Angles are degrees in the game's QAngle convention (pitch, yaw):
//      - pitch > 0 looks DOWN, pitch < 0 looks UP. Confirmed on build 14196: the live view angle
//        clamped at exactly -89.00 when looking straight up.
//      - yaw 0 faces +X; yaw increases counter-clockwise seen from above (toward +Y).
//        (Source SDK AngleVectors: forward = (cos p cos y, cos p sin y, -sin p).)
//  * "FOV" in this module is a cone HALF-angle in degrees around the crosshair (a radius, not a
//    full width). It is measured as the true angle between two 3D directions.
//  * Mouse counts are what SendInput receives. The counts <-> degrees relation is NOT assumed:
//    it comes from a measured, signed MouseScale (see InputSender calibration, a later step).
namespace cs2wall::aim {

struct Angles {
  float pitch = 0.0f;  // degrees
  float yaw = 0.0f;    // degrees
};

constexpr float kMaxPitch = 89.0f;  // the game clamps the live pitch to [-89, 89]

// Wraps a yaw (or any angle difference) into (-180, 180]. Non-finite input is returned unchanged.
float normalizeYaw(float degrees);

// Finite, |pitch| <= 89 (+ tiny tolerance), |yaw| <= 180 (+ tiny tolerance). Use on every angle
// read from the game before trusting it.
bool validViewAngles(Angles a);

// Clamps pitch to [-89, 89] and wraps yaw to (-180, 180]. Callers must check finiteness first.
Angles normalizeAngles(Angles a);

// Direction (unit vector) of a view angle.
glm::vec3 angleToDirection(Angles a);

// Pitch/yaw that look from `eye` to `target`. Returns false when either point is non-finite or
// they are closer than 1e-3 units. A target straight above/below yields pitch +-90 (caller clamps).
bool calcAngles(const glm::vec3& eye, const glm::vec3& target, Angles& out);

// Shortest signed change to go from `from` to `to`: pitch is a plain difference, yaw is wrapped.
Angles deltaAngles(Angles from, Angles to);

// True angle in degrees [0, 180] between two view directions (numerically stable for tiny angles).
float angularDistance(Angles a, Angles b);

// True angle in degrees between the view direction and the direction eye -> target.
// Returns false on non-finite/degenerate input.
bool angleToTarget(Angles view, const glm::vec3& eye, const glm::vec3& target, float& degrees);

// angleToTarget(...) <= fovHalfAngleDegrees. False on degenerate input.
bool inFov(Angles view, const glm::vec3& eye, const glm::vec3& target, float fovHalfAngleDegrees);

// Camera direction from the game's row-major view-projection matrix: floats 12..14 are the camera's
// forward vector (clip.w is the depth along it). On build 14196 this matched dwViewAngles with a mean
// deviation of 0.000 degrees while idle (yaw -90, pitch 0); it differs from dwViewAngles by the view
// punch while shooting, which is exactly what the crosshair does. False when that vector is not unit
// length (stale or garbage matrix).
bool cameraAnglesFromMatrix(const float (&rowMajor)[16], Angles& out);

// Radius in pixels of the cone of half-angle `fovDegrees` around the screen centre, taken from the
// same matrix: pixels per tangent = (screenWidth / 2) * |row0.xyz| (= focal length), so
// radius = (width / 2) * |row0.xyz| * tan(fov). False for fov <= 0 or >= 85 degrees (the circle stops
// being a useful picture) or a degenerate matrix.
bool fovCircleRadiusPixels(const float (&rowMajor)[16], float screenWidthPixels, float fovDegrees, float& radiusPixels);

// Degrees of view change per mouse count, SIGNED, measured by calibration. yawPerCountX is the
// yaw change for +1 count of horizontal mouse movement, pitchPerCountY the pitch change for +1
// count of vertical movement. Zero/non-finite means "not calibrated".
struct MouseScale {
  float yawPerCountX = 0.0f;
  float pitchPerCountY = 0.0f;
  bool valid() const;
  bool operator==(const MouseScale&) const = default;
};

// Counts (fractional) needed to produce the view change `delta`. False if the scale is invalid
// or delta is non-finite.
bool anglesToCounts(Angles delta, MouseScale scale, float& dx, float& dy);

// Turns fractional counts into whole counts for SendInput without losing the remainder.
// Whole counts are truncated toward zero and clamped to +-kMaxCountsPerCall; the fraction (and
// any clamped excess) stays in the accumulator for the next call.
struct CountAccumulator {
  static constexpr int kMaxCountsPerCall = 2000;
  float remainderX = 0.0f;
  float remainderY = 0.0f;
  void add(float dx, float dy, int& wholeX, int& wholeY);
  void reset() { remainderX = remainderY = 0.0f; }
};

}  // namespace cs2wall::aim
