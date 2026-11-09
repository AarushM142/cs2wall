#pragma once
#include <array>
#include <chrono>

#include <Windows.h>

namespace cs2wall {

// Rolling FPS / frame-time statistics over the last N frames.
class FrameStats {
 public:
  void tick(double frameSeconds);
  double fps() const { return avgSeconds_ > 0.0 ? 1.0 / avgSeconds_ : 0.0; }
  double avgMs() const { return avgSeconds_ * 1000.0; }
  double lastMs() const { return lastSeconds_ * 1000.0; }
  double maxMs() const { return maxSeconds_ * 1000.0; }

 private:
  static constexpr int kWindow = 120;
  std::array<double, kWindow> samples_{};
  int index_ = 0;
  int filled_ = 0;
  double sum_ = 0.0;
  double avgSeconds_ = 0.0;
  double lastSeconds_ = 0.0;
  double maxSeconds_ = 0.0;
};

// Sleeps until the next frame deadline: a high-resolution waitable timer for the bulk,
// then a short spin for the last ~0.5 ms.
class FrameLimiter {
 public:
  FrameLimiter();
  ~FrameLimiter();
  FrameLimiter(const FrameLimiter&) = delete;
  FrameLimiter& operator=(const FrameLimiter&) = delete;

  void wait(int targetHz);

 private:
  HANDLE timer_ = nullptr;
  std::chrono::steady_clock::time_point next_{};
};

}  // namespace cs2wall
