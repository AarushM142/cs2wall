// Unit checks for aim/InputSender (with a fake sink: no real mouse input is ever produced here)
// and aim/Calibration (the mouse-scale fit).
#include <cmath>
#include <cstdio>
#include <limits>
#include <vector>

#include "aim/Calibration.h"
#include "aim/InputSender.h"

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

struct FakeSink {
  std::vector<std::pair<int, int>> events;
  bool accept = true;
  InputSender::Sink fn() {
    return [this](int dx, int dy) {
      if (!accept) return false;
      events.emplace_back(dx, dy);
      return true;
    };
  }
};

// Samples for a scale k with optional multiplicative distortion per sample.
static std::vector<CalibrationSample> makeSamples(float k, std::vector<float> distortion = {}) {
  const float counts[] = {10, -10, 25, -25, 50, -50, 100, -100};
  std::vector<CalibrationSample> out;
  for (int i = 0; i < 8; ++i) {
    const float d = distortion.empty() ? 1.0f : distortion[i % distortion.size()];
    out.push_back({counts[i], k * counts[i] * d});
  }
  return out;
}

int main() {
  const float nan = std::numeric_limits<float>::quiet_NaN();
  const MouseScale scale{-0.022f, 0.022f};  // example numbers only

  // --- angles become whole counts; the remainder is carried, never lost ---
  {
    FakeSink sink;
    InputSender s(sink.fn());
    int totalX = 0, totalY = 0;
    // 100 steps of 0.011 deg yaw (= -0.5 count) and 0.0055 deg pitch (= +0.25 count).
    for (int i = 0; i < 100; ++i) {
      const SendResult r = s.sendAngles({0.0055f, 0.011f}, scale);
      CHECK(r.status == SendStatus::Sent || r.status == SendStatus::Nothing);
      totalX += r.x;
      totalY += r.y;
    }
    CHECK(totalX == -50 && totalY == 25);
    int sinkX = 0, sinkY = 0;
    for (auto& e : sink.events) {
      sinkX += e.first;
      sinkY += e.second;
    }
    CHECK(sinkX == -50 && sinkY == 25);
    CHECK(s.stats().totalX == -50 && s.stats().totalY == 25);
    CHECK(s.stats().calls == sink.events.size());
    // Under one count nothing is sent at all.
    FakeSink quiet;
    InputSender q(quiet.fn());
    CHECK(q.sendAngles({0.0f, 0.0044f}, scale).status == SendStatus::Nothing);
    CHECK(quiet.events.empty());
  }

  // --- the carried fraction is visible as owed angle, so a control loop can count it as commanded ---
  {
    FakeSink sink;
    InputSender s(sink.fn());
    Angles p = s.pendingAngles(scale);
    CHECK(p.pitch == 0.0f && p.yaw == 0.0f);
    s.sendAngles({0.0055f, 0.011f}, scale);  // yaw -0.5 count, pitch +0.25 count: nothing whole yet
    p = s.pendingAngles(scale);
    CHECK(near(p.yaw, 0.011f, 1e-6f) && near(p.pitch, 0.0055f, 1e-6f));  // owed angle equals what was asked
    s.sendAngles({0.0f, 0.011f}, scale);  // second half count completes one whole count of yaw
    p = s.pendingAngles(scale);
    CHECK(near(p.yaw, 0.0f, 1e-6f) && near(p.pitch, 0.0055f, 1e-6f));
    s.reset();
    p = s.pendingAngles(scale);
    CHECK(p.pitch == 0.0f && p.yaw == 0.0f);
    CHECK(s.pendingAngles(MouseScale{}).yaw == 0.0f);  // uncalibrated scale: nothing owed
  }

  // --- reset drops the carried fraction ---
  {
    FakeSink sink;
    InputSender s(sink.fn());
    CHECK(s.sendAngles({0.0f, 0.011f}, scale).status == SendStatus::Nothing);  // -0.5 count queued
    s.reset();
    const SendResult r = s.sendAngles({0.0f, 0.011f}, scale);  // would have been -1 count without reset
    CHECK(r.status == SendStatus::Nothing && r.x == 0);
    CHECK(sink.events.empty());
  }

  // --- unusable input is rejected without side effects ---
  {
    FakeSink sink;
    InputSender s(sink.fn());
    CHECK(s.sendAngles({1.0f, 1.0f}, MouseScale{}).status == SendStatus::BadInput);  // uncalibrated
    CHECK(s.sendAngles({nan, 1.0f}, scale).status == SendStatus::BadInput);
    CHECK(s.stats().rejected == 2 && sink.events.empty());
    // A rejected call must not have poisoned the remainder: 3.5 counts => 3 whole, 0.5 carried.
    CHECK(s.sendAngles({0.0f, 0.022f * 3.5f}, scale).x == -3);
  }

  // --- a refused event is counted, dropped, and does not replay later ---
  {
    FakeSink sink;
    InputSender s(sink.fn());
    sink.accept = false;
    const SendResult bad = s.sendAngles({0.0f, 0.022f * 5.5f}, scale);  // -5 counts refused, -0.5 carried
    CHECK(bad.status == SendStatus::SinkFailed && bad.x == 0 && bad.y == 0);
    CHECK(s.stats().failures == 1 && s.stats().calls == 0 && s.stats().totalX == 0);
    sink.accept = true;
    // -0.5 carried + -2.25 new = -2.75: two whole counts go out, the refused five do NOT come back.
    const SendResult next = s.sendAngles({0.0f, 0.022f * 2.25f}, scale);
    CHECK(next.status == SendStatus::Sent && next.x == -2);
  }

  // --- exact counts: clamped per call, zero is a no-op ---
  {
    FakeSink sink;
    InputSender s(sink.fn());
    CHECK(s.sendCounts(0, 0).status == SendStatus::Nothing);
    SendResult r = s.sendCounts(50000, -50000);
    CHECK(r.status == SendStatus::Sent && r.x == CountAccumulator::kMaxCountsPerCall &&
          r.y == -CountAccumulator::kMaxCountsPerCall);
    r = s.sendCounts(7, -3);
    CHECK(r.x == 7 && r.y == -3);
    InputSender noSink{InputSender::Sink{}};
    CHECK(noSink.sendCounts(1, 1).status == SendStatus::SinkFailed);  // empty sink is a failure, not a crash
  }

  // --- calibration fit: recovers scale and sign ---
  {
    ScaleFit f = fitScale(makeSamples(-0.0225f));
    CHECK(f.ok() && near(f.degreesPerCount, -0.0225f, 1e-6f) && f.samples == 8);
    f = fitScale(makeSamples(0.0225f));
    CHECK(f.ok() && near(f.degreesPerCount, 0.0225f, 1e-6f));
    // 2% measurement noise is accepted, and the fit stays close.
    f = fitScale(makeSamples(0.0225f, {1.02f, 0.98f, 1.01f, 0.99f}));
    CHECK(f.ok() && near(f.degreesPerCount, 0.0225f, 0.0005f) && f.maxRelativeResidual < 0.05f);
  }

  // --- calibration fit: refuses data it should not believe ---
  {
    CHECK(fitScale({}).status == FitStatus::TooFewSamples);
    auto few = makeSamples(0.0225f);
    few.resize(kMinCalibrationSamples - 1);
    CHECK(fitScale(few).status == FitStatus::TooFewSamples);

    auto zeroCount = makeSamples(0.0225f);
    zeroCount[2].counts = 0.0f;
    CHECK(fitScale(zeroCount).status == FitStatus::BadSample);
    auto bad = makeSamples(0.0225f);
    bad[3].degrees = nan;
    CHECK(fitScale(bad).status == FitStatus::BadSample);

    auto still = makeSamples(0.0225f);
    for (auto& s : still) s.degrees = 0.0f;  // the game ignored the input
    CHECK(fitScale(still).status == FitStatus::NoMovement);

    auto flipped = makeSamples(0.0225f);
    flipped[4].degrees = -flipped[4].degrees;  // one sample went the other way
    CHECK(fitScale(flipped).status == FitStatus::SignMismatch);

    // Pointer acceleration: bigger moves turn proportionally more. 10..100 counts => up to 2x spread.
    auto accel = makeSamples(0.0225f);
    for (auto& s : accel) s.degrees *= 1.0f + std::fabs(s.counts) / 100.0f;
    CHECK(fitScale(accel).status == FitStatus::Nonlinear);

    auto partial = makeSamples(0.0225f);
    partial[5].degrees = 0.0f;  // one burst produced nothing while the others did
    CHECK(fitScale(partial).status == FitStatus::Nonlinear);

    CHECK(fitScale(makeSamples(50.0f)).status == FitStatus::Implausible);
    CHECK(fitScale(makeSamples(1e-7f)).status == FitStatus::Implausible);

    // A fit result drops straight into the config type and survives its plausibility check.
    const ScaleFit good = fitScale(makeSamples(-0.0225f));
    CHECK(good.ok());
    const MouseScale fromFit{good.degreesPerCount, 0.0225f};
    CHECK(fromFit.valid());
  }

  if (g_failed == 0) std::printf("all inputsender checks passed\n");
  return g_failed == 0 ? 0 : 1;
}
