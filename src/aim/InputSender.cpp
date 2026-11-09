#include "aim/InputSender.h"

#include <Windows.h>

namespace cs2wall::aim {

InputSender::InputSender() {
  sink_ = [this](int dx, int dy) {
    INPUT in{};
    in.type = INPUT_MOUSE;
    in.mi.dx = dx;
    in.mi.dy = dy;
    in.mi.dwFlags = MOUSEEVENTF_MOVE;  // relative; no MOUSEEVENTF_ABSOLUTE, no button flags
    if (SendInput(1, &in, sizeof(INPUT)) == 1) return true;
    stats_.lastError = GetLastError();
    return false;
  };
}

SendResult InputSender::sendAngles(Angles delta, MouseScale scale) {
  float fx = 0.0f, fy = 0.0f;
  if (!anglesToCounts(delta, scale, fx, fy)) {
    ++stats_.rejected;
    return {SendStatus::BadInput, 0, 0};
  }
  int wx = 0, wy = 0;
  remainder_.add(fx, fy, wx, wy);
  return deliver(wx, wy);
}

SendResult InputSender::sendCounts(int dx, int dy) {
  constexpr int kMax = CountAccumulator::kMaxCountsPerCall;
  if (dx > kMax) dx = kMax;
  if (dx < -kMax) dx = -kMax;
  if (dy > kMax) dy = kMax;
  if (dy < -kMax) dy = -kMax;
  return deliver(dx, dy);
}

SendResult InputSender::deliver(int dx, int dy) {
  if (dx == 0 && dy == 0) return {SendStatus::Nothing, 0, 0};
  if (!sink_ || !sink_(dx, dy)) {
    ++stats_.failures;
    return {SendStatus::SinkFailed, 0, 0};
  }
  ++stats_.calls;
  stats_.totalX += dx;
  stats_.totalY += dy;
  return {SendStatus::Sent, dx, dy};
}

}  // namespace cs2wall::aim
