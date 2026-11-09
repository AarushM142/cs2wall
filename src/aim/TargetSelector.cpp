#include "aim/TargetSelector.h"

#include <cmath>

#include "entities/EntityFilter.h"

namespace cs2wall::aim {

namespace {

struct Candidate {
  const EntitySnapshot* player = nullptr;
  Hitbox hitbox = Hitbox::Chest;
  glm::vec3 point{};
  float angle = 0.0f;
};

bool finite3(const glm::vec3& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }

// Joint position and crosshair angle for one hitbox; false when unusable or outside the cone.
bool hitboxInFov(const EntitySnapshot& e, Hitbox h, const SelectorInput& in, glm::vec3& point, float& angle) {
  const int j = static_cast<int>(jointFor(h));
  if (j < 0 || j >= kJointCount) return false;
  point = e.joints[j];
  if (!finite3(point)) return false;
  return angleToTarget(in.view, in.eye, point, angle) && angle <= in.preset->fovDegrees;
}

bool hitboxEnabled(const AimPreset& p, Hitbox h) {
  for (int i = 0; i < kHitboxCount; ++i)
    if (p.hitboxPriority[i] == h) return p.hitboxEnabled[i];
  return false;
}

bool buildCandidate(const EntitySnapshot& e, const SelectorInput& in, Candidate& c) {
  c.player = &e;
  if (e.slot == in.currentSlot && in.currentSlot != 0 && hitboxEnabled(*in.preset, in.currentHitbox) &&
      hitboxInFov(e, in.currentHitbox, in, c.point, c.angle)) {
    c.hitbox = in.currentHitbox;  // stay on the joint already being aimed at
    return true;
  }
  for (int i = 0; i < kHitboxCount; ++i) {
    if (!in.preset->hitboxEnabled[i]) continue;
    if (hitboxInFov(e, in.preset->hitboxPriority[i], in, c.point, c.angle)) {
      c.hitbox = in.preset->hitboxPriority[i];
      return true;
    }
  }
  return false;
}

Target toTarget(const Candidate& c) {
  Target t;
  t.valid = true;
  t.slot = c.player->slot;
  t.hitbox = c.hitbox;
  t.point = c.point;
  t.angleDegrees = c.angle;
  return t;
}

}  // namespace

const char* toString(SelectKind k) {
  switch (k) {
    case SelectKind::None: return "None";
    case SelectKind::Acquired: return "Acquired";
    case SelectKind::Kept: return "Kept";
    case SelectKind::Switched: return "Switched";
  }
  return "?";
}

bool spottedByLocal(const Frame& frame, const EntitySnapshot& e) {
  if (!e.hasSpottedMask || frame.localSlot < 1 || frame.localSlot > kMaxPlayers) return false;
  return ((e.spottedByMask >> (frame.localSlot - 1)) & 1ull) != 0;
}

SelectionOutcome selectTarget(const SelectorInput& in) {
  SelectionOutcome out;
  if (!in.frame || !in.preset || !in.frame->attached || !in.frame->hasLocal || !finite3(in.eye)) return out;
  const Frame& f = *in.frame;

  const FilterSettings filter{/*enemiesOnly=*/true, /*showLocalPlayer=*/false, /*maxDistanceUnits=*/0.0f};
  Candidate best;
  Candidate current;
  bool haveBest = false, haveCurrent = false;

  for (int i = 0; i < f.count && i < kMaxPlayers; ++i) {
    const EntitySnapshot& e = f.players[i];
    if (e.slot == 0 || !e.hasJoints) continue;
    if (classify(e, /*hasLocalTeam=*/true, f.localTeam, /*hasLocalOrigin=*/false, {}, filter) != FilterReason::Pass)
      continue;
    if (in.visibleOnly && !spottedByLocal(f, e)) continue;
    ++out.eligible;

    Candidate c;
    if (!buildCandidate(e, in, c)) continue;
    ++out.inFov;
    if (in.currentSlot != 0 && e.slot == in.currentSlot) {
      current = c;
      haveCurrent = true;
    }
    if (!haveBest || c.angle < best.angle) {
      best = c;
      haveBest = true;
    }
  }

  if (!haveBest) return out;  // nobody to aim at (a current target that left the cone is dropped here)

  const Candidate* chosen = &best;
  if (haveCurrent) {
    const bool challengerWins =
        in.preset->autoSwitch && best.player != current.player &&
        best.angle + in.preset->switchHysteresisDegrees < current.angle;
    if (!challengerWins) chosen = &current;
  }

  out.target = toTarget(*chosen);
  if (in.currentSlot == 0)
    out.kind = SelectKind::Acquired;
  else
    out.kind = (chosen->player->slot == in.currentSlot) ? SelectKind::Kept : SelectKind::Switched;
  return out;
}

}  // namespace cs2wall::aim
