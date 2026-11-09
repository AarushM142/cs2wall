// Unit checks for aim/Humanizer: determinism, delay ranges, min-jerk shape, speed cap, overshoot,
// tracking, tremor, aim-point offset and input hygiene. No game and no clock involved.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <vector>

#include "aim/Humanizer.h"

using namespace cs2wall::aim;

static int g_failed = 0;
#define CHECK(cond)                                         \
  do {                                                      \
    if (!(cond)) {                                          \
      std::printf("FAIL line %d: %s\n", __LINE__, #cond);   \
      ++g_failed;                                           \
    }                                                       \
  } while (0)

static bool near(float a, float b, float eps) { return std::fabs(a - b) < eps; }
static float mag(Angles a) { return std::hypot(a.pitch, a.yaw); }

// Applies each step exactly (no input quantization) to the simulated view.
static Angles advance(Angles view, Angles step) { return {view.pitch + step.pitch, view.yaw + step.yaw}; }

int main() {
  const float nan = std::numeric_limits<float>::quiet_NaN();
  const float dt = 0.001f;

  // --- minimum-jerk shape: half way through the duration, half the distance is covered ---
  {
    HumanizerParams p;
    p.minDurationMs = 200.0f;
    Humanizer h(1);
    h.setParams(p);
    h.beginEngagement(false);
    Angles view{0.0f, 0.0f};
    const Angles target{3.0f, 4.0f};  // distance 5
    float prevErr = 5.0f;
    float err100 = -1.0f;
    for (int k = 1; k <= 400; ++k) {
      view = advance(view, h.step(view, target, dt));
      const float err = mag({target.pitch - view.pitch, target.yaw - view.yaw});
      CHECK(err <= prevErr + 1e-4f);  // never moves away or overshoots
      prevErr = err;
      if (k == 100) err100 = err;
    }
    CHECK(near(err100, 2.5f, 0.01f));  // s(0.5) = 0.5 of 5 degrees
    CHECK(prevErr < 1e-3f);
    CHECK(h.phase() == MovePhase::Track);
    CHECK(h.stats().moves == 1 && h.stats().overshoots == 0);
  }

  // --- speed cap: duration is stretched so the profile peak equals the cap ---
  {
    HumanizerParams p;
    p.maxSpeedDegPerSec = 200.0f;
    Humanizer h(2);
    h.setParams(p);
    h.beginEngagement(false);
    Angles view{0.0f, 0.0f};
    const Angles target{0.0f, 40.0f};
    float peak = 0.0f;
    float err030 = 0.0f, err038 = 0.0f;
    for (int k = 1; k <= 450; ++k) {
      const Angles s = h.step(view, target, dt);
      peak = std::max(peak, mag(s) / dt);
      view = advance(view, s);
      if (k == 300) err030 = std::fabs(target.yaw - view.yaw);
      if (k == 380) err038 = std::fabs(target.yaw - view.yaw);
    }
    CHECK(peak <= 200.0f * 1.001f);
    CHECK(peak >= 190.0f);  // the cap is actually used, not just respected
    CHECK(err030 > 1.0f);   // 1.875*40/200 = 0.375 s long: still moving at 0.30 s
    CHECK(err038 < 0.01f);  // and done by 0.38 s
    CHECK(near(h.stats().peakSpeedDegPerSec, peak, 1e-3f));
  }

  // --- the cap also holds against a fast-moving target ---
  {
    HumanizerParams p;
    p.maxSpeedDegPerSec = 200.0f;
    p.trackingTauMs = 30.0f;
    Humanizer h(3);
    h.setParams(p);
    h.beginEngagement(false);
    Angles view{0.0f, 0.0f};
    float worst = 0.0f;
    for (int k = 1; k <= 300; ++k) {
      const Angles target{0.0f, 600.0f * (k * 0.002f)};  // 600 deg/s runner
      const Angles s = h.step(view, target, 0.002f);
      worst = std::max(worst, mag(s) / 0.002f);
      view = advance(view, s);
    }
    CHECK(worst <= 200.0f * 1.001f);
  }

  // --- delays: seeded, inside the configured ranges, and actually spread out ---
  {
    HumanizerParams p;
    p.minDurationMs = 50.0f;
    p.reactionMinMs = 120.0f;
    p.reactionMaxMs = 250.0f;
    p.switchDelayMinMs = 300.0f;
    p.switchDelayMaxMs = 400.0f;
    float lo = 1e9f, hi = 0.0f;
    for (std::uint64_t seed = 1; seed <= 200; ++seed) {
      Humanizer h(seed);
      h.setParams(p);
      h.beginEngagement(false);
      const float delay = h.stats().lastDelayMs;
      CHECK(delay >= 120.0f && delay <= 250.0f);
      lo = std::min(lo, delay);
      hi = std::max(hi, delay);
      Angles view{0.0f, 0.0f};
      float firstMoveMs = -1.0f;
      for (int k = 1; k <= 400 && firstMoveMs < 0.0f; ++k) {
        const Angles s = h.step(view, {10.0f, 10.0f}, dt);
        if (mag(s) > 0.0f) firstMoveMs = k * dt * 1000.0f;
        view = advance(view, s);
      }
      CHECK(firstMoveMs >= delay - 2.0f && firstMoveMs <= delay + 3.0f);  // no movement before the delay ends
      Humanizer sw(seed);
      sw.setParams(p);
      sw.beginEngagement(true);
      CHECK(sw.stats().lastDelayMs >= 300.0f && sw.stats().lastDelayMs <= 400.0f);
      CHECK(sw.stats().switches == 1 && sw.stats().engagements == 1);
    }
    CHECK(lo < 140.0f && hi > 230.0f);  // covers most of the 120..250 range over 200 seeds
  }

  // --- determinism: same seed, same params, same inputs => identical output; other seed differs ---
  {
    HumanizerParams p = paramsFromPreset(softPreset());
    auto run = [&](std::uint64_t seed) {
      Humanizer h(seed);
      h.setParams(p);
      h.beginEngagement(false);
      Angles view{0.0f, 0.0f};
      std::vector<Angles> out;
      for (int k = 0; k < 600; ++k) {
        const Angles target{1.0f, 3.0f + 0.5f * std::sin(k * 0.02f)};
        const Angles s = h.step(view, target, 0.002f);
        out.push_back(s);
        view = advance(view, s);
      }
      return out;
    };
    const auto a = run(42), b = run(42), c = run(43);
    bool same = true, differs = false;
    for (size_t i = 0; i < a.size(); ++i) {
      same = same && a[i].pitch == b[i].pitch && a[i].yaw == b[i].yaw;
      differs = differs || a[i].pitch != c[i].pitch || a[i].yaw != c[i].yaw;
    }
    CHECK(same);
    CHECK(differs);
  }

  // --- overshoot: goes past the target by the configured size, then returns to it ---
  {
    HumanizerParams p;
    p.minDurationMs = 200.0f;
    p.overshootChance = 1.0f;
    p.overshootDegrees = 2.0f;
    Humanizer h(4);
    h.setParams(p);
    h.beginEngagement(false);
    Angles view{0.0f, 0.0f};
    const Angles target{0.0f, 20.0f};
    float maxYaw = 0.0f;
    for (int k = 1; k <= 2000; ++k) {
      view = advance(view, h.step(view, target, dt));
      maxYaw = std::max(maxYaw, view.yaw);
    }
    CHECK(maxYaw > 20.9f);    // overshoot is 1.0 .. 2.0 degrees
    CHECK(maxYaw < 22.01f);
    CHECK(near(view.yaw, 20.0f, 0.01f));
    CHECK(h.phase() == MovePhase::Track);
    CHECK(h.stats().overshoots == 1 && h.stats().moves == 1);

    // A short move never overshoots, even with chance 1.
    Humanizer s(4);
    s.setParams(p);
    s.beginEngagement(false);
    Angles v{0.0f, 0.0f};
    for (int k = 1; k <= 500; ++k) v = advance(v, s.step(v, {0.0f, 0.5f}, dt));
    CHECK(s.stats().overshoots == 0);
    CHECK(near(v.yaw, 0.5f, 0.01f));
  }

  // --- instant mode: one step closes the whole error, then it keeps locked on ---
  {
    Humanizer h(5);
    h.setParams(HumanizerParams{});
    h.beginEngagement(false);
    const Angles view{1.0f, 2.0f};
    const Angles s = h.step(view, {4.0f, -3.0f}, dt);
    CHECK(s.pitch == 3.0f && s.yaw == -5.0f);
    CHECK(h.phase() == MovePhase::Track);
    const Angles s2 = h.step({4.0f, -3.0f}, {4.5f, -3.0f}, dt);  // target moved 0.5 deg: snaps again
    CHECK(near(s2.pitch, 0.5f, 1e-5f) && near(s2.yaw, 0.0f, 1e-5f));

    // The blatant preset is instant out of the box, and has no reaction delay.
    Humanizer b(5);
    b.setParams(paramsFromPreset(blatantPreset()));
    CHECK(b.params().instant());
    b.beginEngagement(false);
    CHECK(b.stats().lastDelayMs == 0.0f);
    const Angles sb = b.step({0.0f, 0.0f}, {10.0f, 20.0f}, dt);
    CHECK(near(sb.pitch, 10.0f, 1e-4f) && near(sb.yaw, 20.0f, 1e-4f));
  }

  // --- yaw wraps the short way ---
  {
    Humanizer h(6);
    h.setParams(HumanizerParams{});
    h.beginEngagement(false);
    const Angles s = h.step({0.0f, 170.0f}, {0.0f, -170.0f}, dt);
    CHECK(near(s.yaw, 20.0f, 1e-3f));
  }

  // --- tracking: error decays as exp(-t/tau) and a long gap between ticks is clamped ---
  {
    HumanizerParams p;
    p.minDurationMs = 20.0f;
    p.trackingTauMs = 70.0f;
    Humanizer h(7);
    h.setParams(p);
    h.beginEngagement(false);
    Angles view{0.0f, 0.0f};
    for (int k = 0; k < 100; ++k) view = advance(view, h.step(view, {0.0f, 0.0f}, dt));
    CHECK(h.phase() == MovePhase::Track);
    for (int k = 0; k < 70; ++k) view = advance(view, h.step(view, {0.0f, 1.0f}, dt));
    CHECK(near(1.0f - view.yaw, std::exp(-1.0f), 0.01f));  // 70 ms = one time constant

    HumanizerParams q;
    q.trackingTauMs = 70.0f;  // instant move, then exponential tracking
    Humanizer g(8);
    g.setParams(q);
    g.beginEngagement(false);
    (void)g.step({0.0f, 0.0f}, {0.0f, 0.0f}, dt);
    const Angles big = g.step({0.0f, 0.0f}, {0.0f, 1.0f}, 10.0f);  // 10 s gap counts as 50 ms
    CHECK(near(big.yaw, 1.0f - std::exp(-0.05f / 0.07f), 0.01f));
  }

  // --- a target that jumps far away while tracking triggers a fresh, speed-capped move ---
  {
    HumanizerParams p;
    p.minDurationMs = 100.0f;
    p.maxSpeedDegPerSec = 300.0f;
    p.trackingTauMs = 60.0f;
    Humanizer h(9);
    h.setParams(p);
    h.beginEngagement(false);
    Angles view{0.0f, 0.0f};
    for (int k = 0; k < 300; ++k) view = advance(view, h.step(view, {0.0f, 2.0f}, dt));
    CHECK(h.phase() == MovePhase::Track);
    const int movesBefore = h.stats().moves;
    float worst = 0.0f;
    for (int k = 0; k < 600; ++k) {
      const Angles s = h.step(view, {0.0f, 40.0f}, dt);
      worst = std::max(worst, mag(s) / dt);
      view = advance(view, s);
    }
    CHECK(h.stats().moves == movesBefore + 1);
    CHECK(worst <= 300.0f * 1.001f);
    CHECK(near(view.yaw, 40.0f, 0.01f));
  }

  // --- tremor: bounded by its amplitude, actually moving, zero-mean, independent per axis ---
  {
    HumanizerParams p;
    p.tremorDegrees = 0.05f;
    Humanizer h(10);
    h.setParams(p);
    h.beginEngagement(false);
    Angles view{0.0f, 0.0f};
    float maxP = 0.0f, maxY = 0.0f, sumP = 0.0f;
    bool axesDiffer = false;
    const int n = 2000;
    for (int k = 0; k < n; ++k) {
      view = advance(view, h.step(view, {0.0f, 0.0f}, dt));  // instant + locked: view follows target + tremor
      maxP = std::max(maxP, std::fabs(view.pitch));
      maxY = std::max(maxY, std::fabs(view.yaw));
      sumP += view.pitch;
      axesDiffer = axesDiffer || !near(view.pitch, view.yaw, 1e-6f);
    }
    CHECK(maxP <= 0.05f + 1e-4f && maxY <= 0.05f + 1e-4f);
    CHECK(maxP > 0.02f && maxY > 0.02f);
    CHECK(std::fabs(sumP / n) < 0.01f);
    CHECK(axesDiffer);

    HumanizerParams none;  // zero amplitude: exactly on target
    Humanizer z(10);
    z.setParams(none);
    z.beginEngagement(false);
    Angles v{0.0f, 0.0f};
    for (int k = 0; k < 50; ++k) v = advance(v, z.step(v, {1.0f, 2.0f}, dt));
    CHECK(near(v.pitch, 1.0f, 1e-5f) && near(v.yaw, 2.0f, 1e-5f));
  }

  // --- aim-point offset: uniform inside the sphere, zero when disabled ---
  {
    HumanizerParams p;
    p.aimPointOffsetUnits = 1.5f;
    Humanizer h(11);
    h.setParams(p);
    float maxLen = 0.0f, sumLen = 0.0f;
    const int n = 3000;
    for (int i = 0; i < n; ++i) {
      const float len = glm::length(h.rollAimPointOffset());
      maxLen = std::max(maxLen, len);
      sumLen += len;
    }
    CHECK(maxLen <= 1.5f + 1e-4f);
    CHECK(sumLen / n > 1.0f && sumLen / n < 1.25f);  // uniform ball: mean radius = 0.75 R = 1.125
    h.setParams(HumanizerParams{});
    const glm::vec3 z = h.rollAimPointOffset();
    CHECK(z.x == 0.0f && z.y == 0.0f && z.z == 0.0f);
  }

  // --- input hygiene ---
  {
    Humanizer h(12);
    h.setParams(paramsFromPreset(softPreset()));
    const Angles idle = h.step({0.0f, 0.0f}, {5.0f, 5.0f}, dt);
    CHECK(idle.pitch == 0.0f && idle.yaw == 0.0f && h.phase() == MovePhase::Idle);

    h.beginEngagement(false);
    CHECK(h.phase() == MovePhase::Delay);
    const MovePhase before = h.phase();
    for (const Angles bad : {Angles{nan, 0.0f}, Angles{0.0f, nan}}) {
      const Angles a = h.step(bad, {1.0f, 1.0f}, dt);
      const Angles b = h.step({0.0f, 0.0f}, bad, dt);
      CHECK(a.pitch == 0.0f && a.yaw == 0.0f && b.pitch == 0.0f && b.yaw == 0.0f);
    }
    for (float badDt : {0.0f, -1.0f, nan}) {
      const Angles s = h.step({0.0f, 0.0f}, {1.0f, 1.0f}, badDt);
      CHECK(s.pitch == 0.0f && s.yaw == 0.0f);
    }
    CHECK(h.phase() == before);  // bad input neither advanced nor corrupted the state

    h.reset();
    CHECK(h.phase() == MovePhase::Idle);
    const Angles after = h.step({0.0f, 0.0f}, {5.0f, 5.0f}, dt);
    CHECK(after.pitch == 0.0f && after.yaw == 0.0f);
  }

  // --- presets map through unchanged ---
  {
    const AimPreset soft = softPreset();
    const HumanizerParams p = paramsFromPreset(soft);
    CHECK(p.minDurationMs == soft.minDurationMs && p.maxSpeedDegPerSec == soft.maxSpeedDegPerSec);
    CHECK(p.reactionMinMs == soft.reactionMinMs && p.reactionMaxMs == soft.reactionMaxMs);
    CHECK(p.switchDelayMinMs == soft.switchDelayMinMs && p.tremorDegrees == soft.tremorDegrees);
    CHECK(p.durationJitter == kDefaultDurationJitter);
    CHECK(!p.instant());
  }

  // --- the soft preset end to end: delay, capped speed, settles within the tremor amplitude ---
  {
    const AimPreset soft = softPreset();
    Humanizer h(5);
    h.setParams(paramsFromPreset(soft));
    h.beginEngagement(false);
    const float delay = h.stats().lastDelayMs;
    Angles view{0.0f, 0.0f};
    const Angles target{0.0f, 3.0f};
    float firstMoveMs = -1.0f;
    for (int k = 1; k <= 1500; ++k) {
      const Angles s = h.step(view, target, dt);
      if (firstMoveMs < 0.0f && mag(s) > 0.0f) firstMoveMs = k * dt * 1000.0f;
      view = advance(view, s);
    }
    CHECK(firstMoveMs >= 120.0f && firstMoveMs >= delay - 2.0f);
    CHECK(h.stats().peakSpeedDegPerSec <= soft.maxSpeedDegPerSec * 1.001f);
    CHECK(mag({target.pitch - view.pitch, target.yaw - view.yaw}) < soft.tremorDegrees * 1.5f + 0.01f);
  }

  if (g_failed == 0) std::printf("all humanizer checks passed\n");
  return g_failed == 0 ? 0 : 1;
}
