#pragma once
#include <cstdint>
#include <functional>
#include <utility>

#include "aim/AimMath.h"

// Relative mouse movement through Win32 SendInput. This is the only place in the program that
// produces input. It only MOVES the mouse: it never presses a button or a key, so the only state it
// can hold is the fractional-count remainder, which reset() drops.
//
// Whether CS2 accepts injected relative moves, and how many degrees one count turns the view, is NOT
// assumed anywhere: the MouseScale comes from a calibration run that reads the view angles back.
//
// Not thread-safe: one aim thread owns an instance.
namespace cs2wall::aim {

enum class SendStatus {
  Sent,        // counts were handed to the sink
  Nothing,     // less than one whole count accumulated: nothing to send yet (not an error)
  BadInput,    // scale uncalibrated or delta non-finite: nothing was accumulated
  SinkFailed,  // SendInput (or the test sink) refused the event; the whole counts of this call are dropped
};

struct SendResult {
  SendStatus status = SendStatus::Nothing;
  int x = 0;  // whole counts handed to the sink this call
  int y = 0;
};

struct InputStats {
  std::uint64_t calls = 0;     // events handed to the sink successfully
  std::int64_t totalX = 0;     // net counts sent
  std::int64_t totalY = 0;
  std::uint64_t failures = 0;  // sink refusals
  std::uint64_t rejected = 0;  // BadInput results
  std::uint32_t lastError = 0; // GetLastError() of the most recent SendInput failure (0 = none)
};

class InputSender {
 public:
  // Takes whole counts, returns whether the event was accepted. Tests pass a fake so no real mouse
  // ever moves; the default constructor installs the real SendInput sink.
  using Sink = std::function<bool(int dx, int dy)>;

  InputSender();
  explicit InputSender(Sink sink) : sink_(std::move(sink)) {}
  InputSender(const InputSender&) = delete;  // the default sink captures `this`
  InputSender& operator=(const InputSender&) = delete;

  // Converts a view-angle change to counts with the calibrated scale, carries the fractional
  // remainder to the next call, and sends the whole counts as one relative move.
  SendResult sendAngles(Angles delta, MouseScale scale);

  // Sends exact whole counts (calibration). Does not touch the remainder.
  SendResult sendCounts(int dx, int dy);

  // Drops the fractional remainder. Call whenever aiming stops (key released, focus lost, panic).
  void reset() { remainder_.reset(); }

  // The view change still owed by the carried fractional counts. It has been asked for but not sent,
  // so a control loop must count it as already commanded (otherwise it asks for it again every tick).
  Angles pendingAngles(MouseScale scale) const {
    if (!scale.valid()) return {};
    return {remainder_.remainderY * scale.pitchPerCountY, remainder_.remainderX * scale.yawPerCountX};
  }

  const InputStats& stats() const { return stats_; }

 private:
  SendResult deliver(int dx, int dy);

  Sink sink_;
  CountAccumulator remainder_;
  InputStats stats_;
};

}  // namespace cs2wall::aim
