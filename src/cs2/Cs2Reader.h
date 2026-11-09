#pragma once
#include <atomic>
#include <cstdint>
#include <thread>

#include "core/Entity.h"
#include "core/EntityBuffer.h"
#include "cs2/Offsets.h"
#include "cs2/Process.h"

namespace cs2wall::cs2 {

enum class ReaderState : int {
  WaitingForGame,    // cs2.exe not running or modules not loaded yet
  BuildMismatch,     // engine2.dll build number != the dump's build number
  BadOffsets,        // an RVA falls outside its module
  LayoutUnverified,  // controllers found but none matched the designer-name check
  Attached,          // reading normally
};
const char* toString(ReaderState s);

// Owns the reader thread: attaches to cs2.exe, validates module identity / build / layout,
// reads ~64 player slots per tick and publishes Frames to the EntityBuffer.
class Cs2Reader {
 public:
  Cs2Reader(const Offsets& offsets, EntityBuffer& out, bool ignoreBuildMismatch);
  ~Cs2Reader() { stop(); }
  Cs2Reader(const Cs2Reader&) = delete;
  Cs2Reader& operator=(const Cs2Reader&) = delete;

  void start();
  void stop();

  void setReadHz(int hz) { readHz_.store(hz, std::memory_order_relaxed); }
  ReaderState state() const { return state_.load(std::memory_order_relaxed); }
  std::int32_t buildSeen() const { return buildSeen_.load(std::memory_order_relaxed); }
  HWND gameWindow() const {
    return reinterpret_cast<HWND>(gameWindow_.load(std::memory_order_relaxed));
  }

 private:
  void run(std::stop_token st);
  bool attachAndValidate();
  void detach();
  bool readFrame(Frame& f);
  bool readPlayer(std::uintptr_t sys, int slot, std::uintptr_t localPawn, EntitySnapshot& e);
  std::uintptr_t entityByIndex(std::uintptr_t sys, std::uint32_t index) const;
  bool controllerVerified(int slot, std::uintptr_t controller);
  void publishDetached();

  const Offsets& o_;
  EntityBuffer& out_;
  const bool ignoreBuild_;

  Process proc_;
  ModuleInfo client_{};
  ModuleInfo engine_{};

  // Per-slot cache of the designer-name check (re-run only when the controller pointer changes).
  std::array<std::uintptr_t, kMaxPlayers + 1> slotController_{};
  std::array<bool, kMaxPlayers + 1> slotVerified_{};
  int unverifiedStreak_ = 0;
  bool everVerified_ = false;

  std::atomic<int> readHz_{120};
  std::atomic<ReaderState> state_{ReaderState::WaitingForGame};
  std::atomic<std::int32_t> buildSeen_{0};
  std::atomic<std::uintptr_t> gameWindow_{0};
  std::jthread thread_;
};

}  // namespace cs2wall::cs2
