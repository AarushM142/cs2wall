#include "core/FrameTiming.h"

#include <algorithm>

namespace cs2wall {

void FrameStats::tick(double s) {
  lastSeconds_ = s;
  sum_ -= samples_[index_];
  samples_[index_] = s;
  sum_ += s;
  index_ = (index_ + 1) % kWindow;
  if (filled_ < kWindow) ++filled_;
  avgSeconds_ = sum_ / filled_;
  maxSeconds_ = *std::max_element(samples_.begin(), samples_.begin() + filled_);
}

FrameLimiter::FrameLimiter() {
#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif
  timer_ = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                  TIMER_ALL_ACCESS);
  next_ = std::chrono::steady_clock::now();
}

FrameLimiter::~FrameLimiter() {
  if (timer_) CloseHandle(timer_);
}

void FrameLimiter::wait(int targetHz) {
  using clock = std::chrono::steady_clock;
  const auto period = std::chrono::nanoseconds(1'000'000'000LL / std::max(targetHz, 1));
  next_ += period;
  auto now = clock::now();
  if (next_ < now) {  // fell behind: resync instead of bursting
    next_ = now;
    return;
  }
  const auto spinMargin = std::chrono::microseconds(500);
  if (timer_ && next_ - now > spinMargin) {
    const auto sleepFor = next_ - now - spinMargin;
    LARGE_INTEGER due;
    due.QuadPart = -std::chrono::duration_cast<std::chrono::nanoseconds>(sleepFor).count() / 100;
    if (SetWaitableTimer(timer_, &due, 0, nullptr, nullptr, FALSE))
      WaitForSingleObject(timer_, INFINITE);
  }
  while (clock::now() < next_) YieldProcessor();
}

}  // namespace cs2wall
