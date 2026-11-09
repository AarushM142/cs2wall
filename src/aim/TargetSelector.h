#pragma once
#include <cstdint>

#include <glm/glm.hpp>

#include "aim/AimConfig.h"
#include "aim/AimMath.h"
#include "core/Entity.h"

// Picks which player and which joint to aim at. Pure: it reads a published Frame and the caller's
// view state, and has no memory of its own, so the caller passes last tick's choice back in.
//
// Rules, in order:
//   * Eligible = alive, not dormant, not the local player, on the opposing team (the same filter
//     the ESP uses), joints plausible, controller slot known, and - only when `visibleOnly` is set -
//     spotted by the local player.
//   * A player is a candidate when one of the preset's ENABLED hitboxes lies inside the FOV cone.
//     The hitbox is the first enabled entry in priority order that is inside the cone; a target that
//     is already being aimed at keeps its hitbox for as long as that one stays enabled and inside.
//   * Candidates are ranked by the angle between the crosshair and the chosen joint.
//   * The current target is kept while it stays a candidate. With autoSwitch a challenger must be
//     closer to the crosshair by switchHysteresisDegrees to replace it; without it the current
//     target is only dropped when it stops being a candidate.
namespace cs2wall::aim {

// True when the player's spotted mask has the local player's bit set. False when the mask is
// unavailable or the local slot is unknown. NOTE: how well this follows line of sight is unverified.
bool spottedByLocal(const Frame& frame, const EntitySnapshot& e);

enum class SelectKind { None, Acquired, Kept, Switched };
const char* toString(SelectKind k);

struct Target {
  bool valid = false;
  std::uint8_t slot = 0;
  Hitbox hitbox = Hitbox::Chest;
  glm::vec3 point{};         // joint position, world space (no aim-point offset applied)
  float angleDegrees = 0.0f; // angle between the crosshair and `point`
};

struct SelectorInput {
  const Frame* frame = nullptr;
  glm::vec3 eye{};     // local eye position, world space
  Angles view{};       // current crosshair angles, validated by the caller
  const AimPreset* preset = nullptr;
  bool visibleOnly = false;
  std::uint8_t currentSlot = 0;  // last tick's target, 0 = none
  Hitbox currentHitbox = Hitbox::Chest;
};

struct SelectionOutcome {
  SelectKind kind = SelectKind::None;  // Acquired: nothing before; Kept: same target; Switched: replaced one
  Target target;
  int eligible = 0;  // players that passed the eligibility rules
  int inFov = 0;     // of those, how many had an enabled hitbox inside the cone
};

SelectionOutcome selectTarget(const SelectorInput& in);

}  // namespace cs2wall::aim
