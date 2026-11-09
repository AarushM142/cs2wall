#pragma once
#include <cstdint>
#include <mutex>

#include "core/Entity.h"

namespace cs2wall {

// Thread-safe "latest value" exchange between the reader thread (producer) and the
// render thread (consumer). One slot guarded by a mutex; the copy is a fixed-size memcpy
// (~25 KB) so the lock is held for microseconds.
class EntityBuffer {
 public:
  // Producer: stamps the frame with the next sequence number and stores it.
  void publish(Frame& frame);

  // Consumer: copies the latest frame into `out` only if it is newer than `lastSeq`.
  // Returns true when `out` and `lastSeq` were updated.
  bool fetch(Frame& out, std::uint64_t& lastSeq) const;

 private:
  mutable std::mutex mutex_;
  Frame slot_{};
  std::uint64_t nextSeq_ = 1;
};

}  // namespace cs2wall
