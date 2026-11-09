#pragma once
#include <array>
#include <chrono>
#include <cstdint>

#include <glm/glm.hpp>

namespace cs2wall {

constexpr int kMaxPlayers = 64;  // player controller slots 1..64
constexpr int kNameLen = 64;

// Display/filter conversion only. Treating 1 Source unit as 1 inch is an approximation.
constexpr float kUnitsToMeters = 0.0254f;

// Skeleton joints we draw. The mapping joint -> game bone index lives in offsets/cs2_layout.json.
enum class Joint : std::uint8_t {
  Head, Neck, Chest, Spine, Pelvis,
  ShoulderL, ElbowL, HandL,
  ShoulderR, ElbowR, HandR,
  HipL, KneeL, FootL,
  HipR, KneeR, FootR,
  Count
};
constexpr int kJointCount = static_cast<int>(Joint::Count);

// Pairs of joints connected by a skeleton line.
constexpr std::array<std::array<Joint, 2>, 16> kSkeletonLinks = {{
    {Joint::Head, Joint::Neck},        {Joint::Neck, Joint::Chest},
    {Joint::Chest, Joint::Spine},      {Joint::Spine, Joint::Pelvis},
    {Joint::Chest, Joint::ShoulderL},   {Joint::ShoulderL, Joint::ElbowL},
    {Joint::ElbowL, Joint::HandL},     {Joint::Chest, Joint::ShoulderR},
    {Joint::ShoulderR, Joint::ElbowR}, {Joint::ElbowR, Joint::HandR},
    {Joint::Pelvis, Joint::HipL},      {Joint::HipL, Joint::KneeL},
    {Joint::KneeL, Joint::FootL},      {Joint::Pelvis, Joint::HipR},
    {Joint::HipR, Joint::KneeR},       {Joint::KneeR, Joint::FootR},
}};

const char* jointName(Joint j);

struct EntitySnapshot {
  glm::vec3 origin{};      // feet position, world space (CGameSceneNode.m_vecAbsOrigin)
  glm::vec3 viewOffset{};  // eye offset from origin (C_BaseModelEntity.m_vecViewOffset)
  std::int32_t health = 0;
  std::int32_t team = 0;
  std::uint8_t lifeState = 0;
  bool dormant = false;
  bool isLocal = false;
  bool hasJoints = false;  // joints[] passed the plausibility check
  std::uint8_t slot = 0;   // player controller slot 1..64, stable while the player stays connected; 0 = unset
  // m_entitySpottedState.m_bSpottedByMask read as uint64: bit n = spotted by the player in controller
  // slot n+1 (mapping confirmed on build 14196). hasSpottedMask is false when the offsets are missing
  // or the read failed. How fast it follows line of sight is UNVERIFIED (see Offsets::aimGates).
  bool hasSpottedMask = false;
  std::uint64_t spottedByMask = 0;
  char name[kNameLen] = {};
  std::array<glm::vec3, kJointCount> joints{};
};

// One published snapshot of the world. Fixed size, no heap use.
struct Frame {
  std::uint64_t seq = 0;
  bool attached = false;  // false => the game is not readable right now
  std::chrono::steady_clock::time_point stamp{};
  std::array<float, 16> viewMatrixRaw{};  // row-major, as stored by the game
  std::int32_t localTeam = 0;
  bool hasLocal = false;
  int localSlot = 0;  // controller slot (1..64) of the local player, 0 = not found in this frame
  int count = 0;
  std::array<EntitySnapshot, kMaxPlayers> players{};
};

}  // namespace cs2wall
