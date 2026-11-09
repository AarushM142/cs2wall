// Closed-loop checks for aim/AimCore against a SIMULATED game: a plant that applies injected mouse
// counts after a fixed latency, hand-built frames, and a fake sink. No CS2, no real mouse.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <deque>
#include <memory>
#include <vector>

#include "aim/AimCore.h"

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
constexpr float kDt = 0.004f;  // 250 Hz aim tick
static const glm::vec3 kEye{0.0f, 0.0f, 50.0f};
static const MouseScale kScale{-0.022f, 0.022f};  // example numbers; the sim and the core agree on them

// The game as the controller sees it: view angles that change only after the input latency.
struct Plant {
  Angles view{};
  double now = 0.0;
  double latency = 0.020;
  struct Ev {
    double t;
    Angles d;
  };
  std::deque<Ev> queue;
  int sinkCalls = 0;
  bool accept = true;
  bool ignore = false;  // the game accepts events but never turns the camera (paused, input blocked)

  InputSender::Sink sink() {
    return [this](int dx, int dy) {
      ++sinkCalls;
      if (!accept) return false;
      queue.push_back({now + latency, {static_cast<float>(dy) * kScale.pitchPerCountY,
                                       static_cast<float>(dx) * kScale.yawPerCountX}});
      return true;
    };
  }
  void advance(float dt) {
    now += dt;
    if (ignore) {
      queue.clear();
      return;
    }
    while (!queue.empty() && queue.front().t <= now) {
      view.pitch += queue.front().d.pitch;
      view.yaw = normalizeYaw(view.yaw + queue.front().d.yaw);
      queue.pop_front();
    }
  }
};

static EntitySnapshot& addEnemy(Frame& f, int slot, glm::vec3 base) {
  EntitySnapshot& e = f.players[f.count++];
  e = EntitySnapshot{};
  e.slot = static_cast<std::uint8_t>(slot);
  e.team = 2;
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

static void moveEnemy(EntitySnapshot& e, glm::vec3 base) {
  const glm::vec3 d = base - e.origin;
  e.origin = base;
  for (auto& j : e.joints) j += d;
}

// Chest of a player `distance` away at yaw `deg` is level with the eye.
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

static Guards allGood() {
  Guards g;
  g.enabled = g.gatesReady = g.processOk = g.gameFocused = g.menuClosed = g.cursorOk = true;
  g.localAlive = g.notScoped = g.viewAgrees = g.cameraOk = g.frameFresh = g.keyHeld = true;
  g.panicked = false;
  return g;
}

static AimConfig chestConfig(AimMode mode) {
  AimConfig c;
  c.enabled = true;
  c.mode = mode;
  c.mouseScale = kScale;
  c.inputLatencyMs = 20.0f;
  for (AimPreset* p : {&c.soft, &c.blatant}) {
    p->hitboxPriority = {Hitbox::Chest, Hitbox::Head, Hitbox::Neck, Hitbox::Spine, Hitbox::Pelvis};
    p->hitboxEnabled = {true, false, false, false, false};
  }
  return c;
}

struct Rig {
  Plant plant;
  InputSender sender;
  AimCore core;
  std::unique_ptr<Frame> frame = newFrame();
  Guards guards = allGood();
  AimConfig cfg;

  explicit Rig(const AimConfig& c, std::uint64_t seed = 7) : sender(plant.sink()), core(sender, seed), cfg(c) {
    core.setConfig(cfg);
  }
  void tick() {
    TickInput in;
    in.dt = kDt;
    in.guards = guards;
    in.camera = plant.view;
    in.eye = kEye;
    in.frame = frame.get();
    core.tick(in);
    plant.advance(kDt);
  }
  void run(int ticks) {
    for (int i = 0; i < ticks; ++i) tick();
  }
};

static float targetYawOf(const glm::vec3& chest) {
  Angles a;
  calcAngles(kEye, chest, a);
  return a.yaw;
}

int main() {
  // --- ledger ---
  {
    InflightLedger l;
    l.add(0.00, {1.0f, 2.0f});
    l.add(0.01, {0.5f, 0.5f});
    Angles s = l.sum(0.015, 0.020);  // both younger than 20 ms
    CHECK(std::fabs(s.pitch - 1.5f) < 1e-6f && std::fabs(s.yaw - 2.5f) < 1e-6f && l.size() == 2);
    s = l.sum(0.025, 0.020);  // the first one is 25 ms old: dropped
    CHECK(std::fabs(s.pitch - 0.5f) < 1e-6f && l.size() == 1);
    s = l.sum(1.0, 0.020);
    CHECK(s.pitch == 0.0f && s.yaw == 0.0f && l.size() == 0);
    l.add(0.0, {1.0f, 0.0f});
    l.clear();
    CHECK(l.sum(0.0, 1.0).pitch == 0.0f);
    // A zero window counts nothing as in flight.
    l.add(0.0, {1.0f, 1.0f});
    CHECK(l.sum(0.0, 0.0).pitch == 0.0f);
    // sumAged: only entries inside the age band count; older ones are dropped, younger ones are kept.
    InflightLedger aged;
    aged.add(0.00, {1.0f, 0.0f});
    aged.add(0.30, {2.0f, 0.0f});
    aged.add(0.55, {4.0f, 0.0f});
    s = aged.sumAged(0.60, 0.10, 0.50);  // ages 0.60 (dropped), 0.30 (counted), 0.05 (too young)
    CHECK(std::fabs(s.pitch - 2.0f) < 1e-6f && aged.size() == 2);
    // Overflow keeps the newest 256 entries.
    InflightLedger big;
    for (int i = 0; i < 300; ++i) big.add(i * 0.001, {1.0f, 0.0f});
    CHECK(big.size() == 256);
    CHECK(std::fabs(big.sum(0.3, 10.0).pitch - 256.0f) < 1e-3f);
  }

  // --- guard order ---
  {
    Guards g = allGood();
    CHECK(firstBlocker(g) == Blocker::None);
    g.keyHeld = false;
    CHECK(firstBlocker(g) == Blocker::KeyUp);
    g.enabled = false;
    g.panicked = true;
    CHECK(firstBlocker(g) == Blocker::NotEnabled);
    g.enabled = true;
    CHECK(firstBlocker(g) == Blocker::Panicked);
    g.panicked = false;
    g.gameFocused = false;
    g.menuClosed = false;
    CHECK(firstBlocker(g) == Blocker::GameNotFocused);
  }

  // --- blatant: instant snap, no overshoot with the in-flight compensation ---
  {
    Rig rig(chestConfig(AimMode::Blatant));
    addEnemy(*rig.frame, 2, atYaw(3.0f));
    const float target = targetYawOf(atYaw(3.0f) + glm::vec3(0, 0, 50));
    float maxOver = -1e9f;
    double tReach = -1.0;
    for (int i = 0; i < 250; ++i) {
      rig.tick();
      maxOver = std::max(maxOver, rig.plant.view.yaw - target);
      if (tReach < 0.0 && std::fabs(rig.plant.view.yaw - target) < 0.1f) tReach = rig.plant.now;
    }
    CHECK(std::fabs(rig.plant.view.yaw - target) < 0.05f);
    CHECK(maxOver < 0.1f);                  // never goes past the target
    CHECK(tReach > 0.0 && tReach < 0.08);   // arrives about one latency after the key press
    CHECK(rig.core.stats().state == AimState::Track);
    CHECK(rig.core.stats().targetSlot == 2);
    CHECK(rig.core.stats().engagements == 1);
  }

  // --- negative control: without latency compensation the same loop overshoots badly ---
  {
    AimConfig cfg = chestConfig(AimMode::Blatant);
    cfg.inputLatencyMs = 0.0f;  // ledger window of zero: nothing counts as in flight
    Rig rig(cfg);
    addEnemy(*rig.frame, 2, atYaw(3.0f));
    const float target = targetYawOf(atYaw(3.0f) + glm::vec3(0, 0, 50));
    float maxOver = -1e9f;
    for (int i = 0; i < 100; ++i) {
      rig.tick();
      maxOver = std::max(maxOver, rig.plant.view.yaw - target);
    }
    CHECK(maxOver > 3.0f);  // roughly 4 extra copies of the 3 degree correction land
  }

  // --- blatant tracks a moving target within about one latency of lag ---
  {
    Rig rig(chestConfig(AimMode::Blatant));
    addEnemy(*rig.frame, 2, atYaw(5.0f));
    float worst = 0.0f;
    for (int i = 0; i < 500; ++i) {  // 2 s, target sweeps 30 deg/s
      const float yaw = 5.0f + 30.0f * static_cast<float>(rig.plant.now);
      moveEnemy(rig.frame->players[0], atYaw(yaw));
      rig.tick();
      if (rig.plant.now > 0.5) worst = std::max(worst, std::fabs(rig.plant.view.yaw - targetYawOf(atYaw(yaw) + glm::vec3(0, 0, 50))));
    }
    CHECK(worst < 1.0f);
    CHECK(rig.core.stats().state == AimState::Track);
  }

  // --- soft: reaction delay, speed cap, settles near the target ---
  {
    Rig rig(chestConfig(AimMode::Soft));
    addEnemy(*rig.frame, 2, atYaw(2.5f));
    const float target = targetYawOf(atYaw(2.5f) + glm::vec3(0, 0, 50));
    double firstMove = -1.0;
    float maxSpeed = 0.0f;
    Angles prev = rig.plant.view;
    bool sawAcquire = false;
    for (int i = 0; i < 700; ++i) {  // 2.8 s
      rig.tick();
      sawAcquire = sawAcquire || rig.core.stats().state == AimState::Acquire;
      const Angles d = deltaAngles(prev, rig.plant.view);
      prev = rig.plant.view;
      maxSpeed = std::max(maxSpeed, std::hypot(d.pitch, d.yaw) / kDt);
      if (firstMove < 0.0 && std::hypot(d.pitch, d.yaw) > 0.0f) firstMove = rig.plant.now;
    }
    CHECK(sawAcquire);
    CHECK(firstMove >= 0.120);  // seeded reaction delay is at least 120 ms (plus the 20 ms input latency)
    CHECK(firstMove < 0.45);
    CHECK(maxSpeed <= 160.0f * 1.10f);
    CHECK(std::fabs(rig.plant.view.yaw - target) < 0.12f);
    CHECK(rig.core.stats().humanizer.moves >= 1);
  }

  // --- releasing the key stops everything and clears the in-flight state ---
  {
    Rig rig(chestConfig(AimMode::Blatant));
    addEnemy(*rig.frame, 2, atYaw(3.0f));
    rig.run(60);
    CHECK(rig.plant.sinkCalls > 0);
    rig.guards.keyHeld = false;
    rig.tick();
    const int callsAtRelease = rig.plant.sinkCalls;
    rig.run(100);
    CHECK(rig.plant.sinkCalls == callsAtRelease);
    CHECK(rig.core.stats().state == AimState::Idle && rig.core.stats().blocker == Blocker::KeyUp);
    CHECK(rig.core.stats().targetSlot == 0 && rig.core.stats().inflightDeg == 0.0f);
    CHECK(rig.core.stats().releases >= 1);
    rig.guards.keyHeld = true;  // pressing again starts a fresh engagement
    rig.run(10);
    CHECK(rig.core.stats().engagements == 2 && rig.core.stats().targetSlot == 2);
  }

  // --- every guard blocks input from a cold start, and stops an engagement the tick it fails ---
  {
    struct Case {
      const char* name;
      bool Guards::*field;
      bool failingValue;
      Blocker expect;
    };
    const Case cases[] = {
        {"enabled", &Guards::enabled, false, Blocker::NotEnabled},
        {"panicked", &Guards::panicked, true, Blocker::Panicked},
        {"gatesReady", &Guards::gatesReady, false, Blocker::GatesNotReady},
        {"processOk", &Guards::processOk, false, Blocker::ProcessLost},
        {"gameFocused", &Guards::gameFocused, false, Blocker::GameNotFocused},
        {"menuClosed", &Guards::menuClosed, false, Blocker::MenuOpen},
        {"cursorOk", &Guards::cursorOk, false, Blocker::CursorVisible},
        {"localAlive", &Guards::localAlive, false, Blocker::LocalDead},
        {"notScoped", &Guards::notScoped, false, Blocker::Scoped},
        {"viewAgrees", &Guards::viewAgrees, false, Blocker::ViewDisagrees},
        {"cameraOk", &Guards::cameraOk, false, Blocker::CameraInvalid},
        {"frameFresh", &Guards::frameFresh, false, Blocker::FrameStale},
        {"keyHeld", &Guards::keyHeld, false, Blocker::KeyUp},
    };
    for (const Case& c : cases) {
      {  // cold start with the guard failing: not a single event
        Rig rig(chestConfig(AimMode::Blatant));
        addEnemy(*rig.frame, 2, atYaw(3.0f));
        rig.guards.*c.field = c.failingValue;
        rig.run(60);
        if (rig.plant.sinkCalls != 0) std::printf("guard '%s' let input through\n", c.name);
        CHECK(rig.plant.sinkCalls == 0);
        CHECK(rig.core.stats().blocker == c.expect);
        CHECK(rig.core.stats().state != AimState::Track);
      }
      {  // engaged first, then the guard fails: input stops immediately and state is dropped
        Rig rig(chestConfig(AimMode::Blatant));
        addEnemy(*rig.frame, 2, atYaw(3.0f));
        rig.run(30);
        CHECK(rig.core.stats().targetSlot == 2);
        rig.guards.*c.field = c.failingValue;
        rig.tick();
        const int after = rig.plant.sinkCalls;
        rig.run(40);
        if (rig.plant.sinkCalls != after) std::printf("guard '%s' did not stop input\n", c.name);
        CHECK(rig.plant.sinkCalls == after);
        CHECK(rig.core.stats().targetSlot == 0 && rig.core.stats().inflightDeg == 0.0f);
        CHECK(rig.core.stats().blocker == c.expect);
      }
    }
  }

  // --- losing the target: Idle, then the next target gets the switch pause (soft) ---
  {
    Rig rig(chestConfig(AimMode::Soft));
    addEnemy(*rig.frame, 2, atYaw(2.0f));
    rig.run(250);  // engaged and settled
    CHECK(rig.core.stats().state == AimState::Track);
    const glm::vec3 home = rig.frame->players[0].origin;
    moveEnemy(rig.frame->players[0], atYaw(40.0f));  // far outside the soft cone
    rig.tick();
    CHECK(rig.core.stats().state == AimState::Idle && rig.core.stats().targetSlot == 0);
    CHECK(rig.core.stats().releases >= 1);
    moveEnemy(rig.frame->players[0], home);  // back in the cone
    rig.tick();
    CHECK(rig.core.stats().state == AimState::Cooldown);  // a pause, not an immediate move
    CHECK(rig.core.stats().humanizer.lastDelayMs >= 150.0f && rig.core.stats().humanizer.lastDelayMs <= 300.0f);
    const int calls = rig.plant.sinkCalls;
    rig.run(static_cast<int>(0.14f / kDt));
    CHECK(rig.plant.sinkCalls == calls);  // nothing sent during the first 140 ms of the pause
  }

  // --- a replaced target (autoSwitch) also pauses; blatant has no pause ---
  {
    AimConfig cfg = chestConfig(AimMode::Soft);
    Rig rig(cfg);
    addEnemy(*rig.frame, 2, atYaw(2.0f));
    addEnemy(*rig.frame, 3, atYaw(3.5f));  // inside the 4 deg soft cone both before and after the camera settles on slot 2
    rig.run(250);
    CHECK(rig.core.stats().targetSlot == 2 || rig.core.stats().targetSlot == 3);
    const int first = rig.core.stats().targetSlot;
    rig.frame->players[first == 2 ? 0 : 1].health = 0;  // the current target dies
    rig.tick();
    CHECK(rig.core.stats().targetSlot != first && rig.core.stats().targetSlot != 0);
    CHECK(rig.core.stats().state == AimState::Cooldown);

    Rig fast(chestConfig(AimMode::Blatant));
    addEnemy(*fast.frame, 2, atYaw(2.0f));
    addEnemy(*fast.frame, 3, atYaw(-3.0f));
    fast.run(100);
    const int fastFirst = fast.core.stats().targetSlot;
    fast.frame->players[fastFirst == 2 ? 0 : 1].health = 0;
    fast.tick();
    CHECK(fast.core.stats().targetSlot != fastFirst && fast.core.stats().targetSlot != 0);
    CHECK(fast.core.stats().humanizer.lastDelayMs == 0.0f);
  }

  // --- repeated SendInput failures latch until the key is released ---
  {
    Rig rig(chestConfig(AimMode::Blatant));
    addEnemy(*rig.frame, 2, atYaw(10.0f));
    rig.plant.accept = false;
    rig.run(200);
    CHECK(rig.plant.sinkCalls == AimCore::kMaxConsecutiveSendFailures);  // gave up after exactly N tries
    CHECK(rig.core.stats().blocker == Blocker::InputFailing);
    CHECK(rig.core.stats().input.failures == static_cast<std::uint64_t>(AimCore::kMaxConsecutiveSendFailures));
    rig.guards.keyHeld = false;
    rig.tick();
    rig.guards.keyHeld = true;
    rig.plant.accept = true;
    rig.run(50);
    CHECK(rig.core.stats().blocker == Blocker::None && rig.core.stats().input.calls > 0);
  }

  // --- stall watchdog: input that has no effect latches off after a bounded amount of motion ---
  {
    Rig rig(chestConfig(AimMode::Blatant));
    addEnemy(*rig.frame, 2, atYaw(3.0f));
    rig.plant.ignore = true;
    rig.run(400);  // 1.6 s of a game that never turns the camera
    CHECK(rig.core.stats().blocker == Blocker::InputFailing);
    CHECK(rig.plant.sinkCalls > 0 && rig.plant.sinkCalls <= 12);
    CHECK(std::fabs(static_cast<float>(rig.core.stats().input.totalX) * kScale.yawPerCountX) < 30.0f);
    const int latched = rig.plant.sinkCalls;
    rig.run(100);
    CHECK(rig.plant.sinkCalls == latched);  // stays off while the key is held
    rig.guards.keyHeld = false;             // release clears the latch ...
    rig.tick();
    rig.plant.ignore = false;               // ... and a working game aims again
    rig.guards.keyHeld = true;
    rig.run(120);
    const float want = targetYawOf(atYaw(3.0f) + glm::vec3(0, 0, 50));
    CHECK(rig.core.stats().blocker == Blocker::None && std::fabs(rig.plant.view.yaw - want) < 0.1f);
  }

  // --- a legitimate large snap is not mistaken for a stall ---
  {
    Rig rig(chestConfig(AimMode::Blatant));
    addEnemy(*rig.frame, 2, atYaw(50.0f));
    rig.run(150);
    const float want = targetYawOf(atYaw(50.0f) + glm::vec3(0, 0, 50));
    CHECK(rig.core.stats().blocker == Blocker::None);
    CHECK(std::fabs(rig.plant.view.yaw - want) < 0.1f);
  }

  // --- config: disabled means no input; switching mode drops the engagement ---
  {
    AimConfig off = chestConfig(AimMode::Blatant);
    off.enabled = false;
    Rig rig(off);
    addEnemy(*rig.frame, 2, atYaw(3.0f));
    rig.guards.enabled = false;
    rig.run(50);
    CHECK(rig.plant.sinkCalls == 0 && rig.core.stats().state == AimState::Disabled);

    Rig modes(chestConfig(AimMode::Blatant));
    addEnemy(*modes.frame, 2, atYaw(3.0f));
    modes.run(30);
    CHECK(modes.core.stats().targetSlot == 2);
    AimConfig soft = modes.cfg;
    soft.mode = AimMode::Soft;
    modes.core.setConfig(soft);
    CHECK(modes.core.stats().releases >= 1);
    modes.tick();
    CHECK(modes.core.stats().engagements == 2);  // restarted under the new preset (soft: with a delay)
    CHECK(modes.core.stats().state == AimState::Acquire);
  }

  // --- an uncalibrated scale never produces input (and trips the failure latch, not a crash) ---
  {
    AimConfig bad = chestConfig(AimMode::Blatant);
    bad.mouseScale = MouseScale{};
    Rig rig(bad);
    addEnemy(*rig.frame, 2, atYaw(3.0f));
    rig.run(100);
    CHECK(rig.plant.sinkCalls == 0);
    CHECK(rig.core.stats().input.rejected > 0);
  }

  if (g_failed == 0) std::printf("all aimcore checks passed\n");
  return g_failed == 0 ? 0 : 1;
}
