// Unit checks for aim/TargetSelector: eligibility, FOV cone, hitbox priority and stickiness,
// ranking, hysteresis, visible-only gating. Frames are hand-built; the game is never involved.
#include <cmath>
#include <cstdio>
#include <limits>
#include <memory>

#include "aim/TargetSelector.h"

using namespace cs2wall;
using namespace cs2wall::aim;

static int g_failed = 0;
#define CHECK(cond)                                         \
  do {                                                      \
    if (!(cond)) {                                          \
      std::printf("FAIL line %d: %s\n", __LINE__, #cond);   \
      ++g_failed;                                           \
    }                                                       \
  } while (0)

constexpr float kDeg = 3.14159265358979f / 180.0f;
static const glm::vec3 kEye{0.0f, 0.0f, 50.0f};  // test eye; a chest joint at z=50 sits level with it

// Adds a living enemy-by-default player standing at `base`. Joint heights are test numbers only.
static EntitySnapshot& addPlayer(Frame& f, int slot, int team, glm::vec3 base) {
  EntitySnapshot& e = f.players[f.count++];
  e = EntitySnapshot{};
  e.slot = static_cast<std::uint8_t>(slot);
  e.team = team;
  e.health = 100;
  e.origin = base;
  e.hasJoints = true;
  e.joints[static_cast<int>(Joint::Head)] = base + glm::vec3(0, 0, 64);
  e.joints[static_cast<int>(Joint::Neck)] = base + glm::vec3(0, 0, 58);
  e.joints[static_cast<int>(Joint::Chest)] = base + glm::vec3(0, 0, 50);
  e.joints[static_cast<int>(Joint::Spine)] = base + glm::vec3(0, 0, 42);
  e.joints[static_cast<int>(Joint::Pelvis)] = base + glm::vec3(0, 0, 36);
  return e;
}

// Player `distance` units away at yaw `deg` relative to the +X axis, chest level with the eye.
static glm::vec3 atYaw(float deg, float distance = 500.0f) {
  return {distance * std::cos(deg * kDeg), distance * std::sin(deg * kDeg), 0.0f};
}

static std::unique_ptr<Frame> newFrame() {
  auto f = std::make_unique<Frame>();
  f->attached = true;
  f->hasLocal = true;
  f->localTeam = 3;
  return f;
}

static AimPreset chestOnly(float fov) {
  AimPreset p = blatantPreset();
  p.fovDegrees = fov;
  p.hitboxPriority = {Hitbox::Chest, Hitbox::Head, Hitbox::Neck, Hitbox::Spine, Hitbox::Pelvis};
  p.hitboxEnabled = {true, false, false, false, false};
  return p;
}

static SelectorInput input(const Frame& f, const AimPreset& p) {
  SelectorInput in;
  in.frame = &f;
  in.eye = kEye;
  in.view = {0.0f, 0.0f};
  in.preset = &p;
  return in;
}

int main() {
  const float nan = std::numeric_limits<float>::quiet_NaN();

  // --- eligibility: only a living, non-dormant, opposing, non-local player with joints counts ---
  {
    auto f = newFrame();
    addPlayer(*f, 2, 2, atYaw(0.0f));                         // the one valid enemy
    addPlayer(*f, 3, 3, atYaw(1.0f));                         // teammate
    addPlayer(*f, 4, 2, atYaw(1.0f)).health = 0;              // dead (health)
    addPlayer(*f, 5, 2, atYaw(1.0f)).lifeState = 2;           // dead (lifeState)
    addPlayer(*f, 6, 2, atYaw(1.0f)).dormant = true;          // dormant
    addPlayer(*f, 7, 3, atYaw(1.0f)).isLocal = true;          // local player
    addPlayer(*f, 8, 2, atYaw(1.0f)).hasJoints = false;       // joints failed the plausibility check
    addPlayer(*f, 9, 2, atYaw(1.0f)).slot = 0;                // slot unknown
    const AimPreset p = blatantPreset();
    const SelectionOutcome o = selectTarget(input(*f, p));
    CHECK(o.eligible == 1 && o.inFov == 1);
    CHECK(o.target.valid && o.target.slot == 2 && o.kind == SelectKind::Acquired);
  }

  // --- hitbox choice: first enabled entry in priority order that is inside the cone ---
  {
    auto f = newFrame();
    addPlayer(*f, 2, 2, atYaw(0.0f));
    const AimPreset blatant = blatantPreset();  // Head first
    SelectionOutcome o = selectTarget(input(*f, blatant));
    CHECK(o.target.hitbox == Hitbox::Head);
    CHECK(o.target.point == f->players[0].joints[static_cast<int>(Joint::Head)]);
    CHECK(o.target.angleDegrees > 1.0f && o.target.angleDegrees < 2.0f);  // atan(14/500) = 1.6 deg

    const AimPreset soft = softPreset();  // Chest first
    o = selectTarget(input(*f, soft));
    CHECK(o.target.hitbox == Hitbox::Chest && o.target.angleDegrees < 0.01f);

    AimPreset noHead = blatantPreset();  // head disabled: falls through to the next enabled entry
    noHead.hitboxEnabled = {false, true, true, true, true};
    o = selectTarget(input(*f, noHead));
    CHECK(o.target.hitbox == Hitbox::Neck);

    // A hitbox outside the cone is skipped even if it has priority: a 1.0 deg cone excludes the head
    // (1.6 deg) but still contains the neck (atan(8/500) = 0.92 deg), the next entry in the list.
    AimPreset narrow = blatantPreset();
    narrow.fovDegrees = 1.0f;
    o = selectTarget(input(*f, narrow));
    CHECK(o.target.valid && o.target.hitbox == Hitbox::Neck);
    narrow.fovDegrees = 0.5f;  // now only the chest (0 deg) is inside
    o = selectTarget(input(*f, narrow));
    CHECK(o.target.valid && o.target.hitbox == Hitbox::Chest);

    // A joint with a non-finite position is unusable and skipped.
    f->players[0].joints[static_cast<int>(Joint::Head)].x = nan;
    o = selectTarget(input(*f, blatant));
    CHECK(o.target.valid && o.target.hitbox == Hitbox::Neck);
  }

  // --- FOV cone edge, in degrees of true angle ---
  {
    auto f = newFrame();
    addPlayer(*f, 2, 2, atYaw(8.0f));
    addPlayer(*f, 3, 2, atYaw(12.0f));
    const AimPreset p = chestOnly(10.0f);
    const SelectionOutcome o = selectTarget(input(*f, p));
    CHECK(o.eligible == 2 && o.inFov == 1);
    CHECK(o.target.slot == 2 && std::fabs(o.target.angleDegrees - 8.0f) < 0.05f);

    // Yaw wrap: view at 179 deg, enemy at -179 deg is 2 deg away, not 358.
    auto g = newFrame();
    addPlayer(*g, 2, 2, atYaw(-179.0f));
    const AimPreset q = chestOnly(3.0f);
    SelectorInput in = input(*g, q);
    in.view = {0.0f, 179.0f};
    const SelectionOutcome w = selectTarget(in);
    CHECK(w.target.valid && std::fabs(w.target.angleDegrees - 2.0f) < 0.05f);
  }

  // --- ranking: closest to the crosshair wins ---
  {
    auto f = newFrame();
    addPlayer(*f, 2, 2, atYaw(5.0f));
    addPlayer(*f, 3, 2, atYaw(-3.0f));
    addPlayer(*f, 4, 2, atYaw(7.0f));
    const AimPreset p = chestOnly(10.0f);
    const SelectionOutcome o = selectTarget(input(*f, p));
    CHECK(o.target.slot == 3 && o.kind == SelectKind::Acquired && o.inFov == 3);
  }

  // --- keeping, hysteresis and switching ---
  {
    AimPreset p = chestOnly(10.0f);
    p.autoSwitch = true;
    p.switchHysteresisDegrees = 2.0f;

    auto f = newFrame();
    addPlayer(*f, 2, 2, atYaw(5.0f));  // current
    addPlayer(*f, 3, 2, atYaw(4.0f));  // closer, but only by 1 deg < hysteresis
    SelectorInput in = input(*f, p);
    in.currentSlot = 2;
    in.currentHitbox = Hitbox::Chest;
    SelectionOutcome o = selectTarget(in);
    CHECK(o.target.slot == 2 && o.kind == SelectKind::Kept);

    f->players[1].origin = atYaw(2.0f);  // 3 deg closer: beats the hysteresis
    f->players[1].joints[static_cast<int>(Joint::Chest)] = atYaw(2.0f) + glm::vec3(0, 0, 50);
    o = selectTarget(in);
    CHECK(o.target.slot == 3 && o.kind == SelectKind::Switched);

    AimPreset noSwitch = p;
    noSwitch.autoSwitch = false;  // never swaps while the current target is still usable
    SelectorInput in2 = input(*f, noSwitch);
    in2.currentSlot = 2;
    o = selectTarget(in2);
    CHECK(o.target.slot == 2 && o.kind == SelectKind::Kept);

    // The current target leaves the cone: replaced by the other candidate => Switched (switch delay).
    f->players[0].joints[static_cast<int>(Joint::Chest)] = atYaw(25.0f) + glm::vec3(0, 0, 50);
    o = selectTarget(in2);
    CHECK(o.target.slot == 3 && o.kind == SelectKind::Switched);

    // ...and with nobody left there is no target at all.
    f->players[1].joints[static_cast<int>(Joint::Chest)] = atYaw(25.0f) + glm::vec3(0, 0, 50);
    o = selectTarget(in2);
    CHECK(!o.target.valid && o.kind == SelectKind::None && o.eligible == 2 && o.inFov == 0);

    // The current target dies: the other player takes over.
    auto g = newFrame();
    addPlayer(*g, 2, 2, atYaw(1.0f)).health = 0;
    addPlayer(*g, 3, 2, atYaw(6.0f));
    SelectorInput in3 = input(*g, p);
    in3.currentSlot = 2;
    o = selectTarget(in3);
    CHECK(o.target.slot == 3 && o.kind == SelectKind::Switched);
  }

  // --- a target being aimed at keeps its hitbox while that hitbox stays usable ---
  {
    auto f = newFrame();
    addPlayer(*f, 2, 2, atYaw(0.0f));
    const AimPreset p = blatantPreset();  // Head has priority
    SelectorInput in = input(*f, p);
    in.currentSlot = 2;
    in.currentHitbox = Hitbox::Chest;
    SelectionOutcome o = selectTarget(in);
    CHECK(o.target.hitbox == Hitbox::Chest && o.kind == SelectKind::Kept);

    AimPreset chestOff = p;
    chestOff.hitboxEnabled = {true, true, false, true, true};  // Head, Neck, Chest(off), Spine, Pelvis
    SelectorInput in2 = input(*f, chestOff);
    in2.currentSlot = 2;
    in2.currentHitbox = Hitbox::Chest;
    o = selectTarget(in2);
    CHECK(o.target.hitbox == Hitbox::Head);  // the sticky hitbox was disabled: back to priority order
  }

  // --- visible only: needs the spotted bit of the LOCAL slot ---
  {
    auto f = newFrame();
    f->localSlot = 5;  // bit 4
    EntitySnapshot& a = addPlayer(*f, 2, 2, atYaw(1.0f));
    a.hasSpottedMask = true;
    a.spottedByMask = 1ull << 4;
    EntitySnapshot& b = addPlayer(*f, 3, 2, atYaw(-1.0f));
    b.hasSpottedMask = true;
    b.spottedByMask = 1ull << 5;  // spotted by somebody else only
    addPlayer(*f, 4, 2, atYaw(2.0f));  // mask unreadable
    AimPreset p = chestOnly(10.0f);

    SelectorInput in = input(*f, p);
    SelectionOutcome o = selectTarget(in);
    CHECK(o.eligible == 3 && o.inFov == 3);
    in.visibleOnly = true;
    o = selectTarget(in);
    CHECK(o.eligible == 1 && o.target.slot == 2);

    f->localSlot = 0;  // local slot unknown: nothing counts as visible
    o = selectTarget(in);
    CHECK(!o.target.valid && o.eligible == 0);

    // Bit mapping edges.
    EntitySnapshot e;
    e.hasSpottedMask = true;
    Frame fr;
    e.spottedByMask = 1ull;
    fr.localSlot = 1;
    CHECK(spottedByLocal(fr, e));
    fr.localSlot = 2;
    CHECK(!spottedByLocal(fr, e));
    e.spottedByMask = 1ull << 63;
    fr.localSlot = 64;
    CHECK(spottedByLocal(fr, e));
    fr.localSlot = 65;
    CHECK(!spottedByLocal(fr, e));
    e.hasSpottedMask = false;
    fr.localSlot = 64;
    CHECK(!spottedByLocal(fr, e));
  }

  // --- unusable inputs give "no target", never a crash ---
  {
    auto f = newFrame();
    addPlayer(*f, 2, 2, atYaw(0.0f));
    const AimPreset p = blatantPreset();
    SelectorInput in = input(*f, p);

    SelectorInput bad = in;
    bad.frame = nullptr;
    CHECK(selectTarget(bad).kind == SelectKind::None);
    bad = in;
    bad.preset = nullptr;
    CHECK(selectTarget(bad).kind == SelectKind::None);
    bad = in;
    bad.eye.x = nan;
    CHECK(selectTarget(bad).kind == SelectKind::None);
    bad = in;
    bad.view.yaw = nan;
    CHECK(selectTarget(bad).kind == SelectKind::None);

    f->attached = false;
    CHECK(selectTarget(in).kind == SelectKind::None);
    f->attached = true;
    f->hasLocal = false;
    CHECK(selectTarget(in).kind == SelectKind::None);
  }

  if (g_failed == 0) std::printf("all targetselector checks passed\n");
  return g_failed == 0 ? 0 : 1;
}
