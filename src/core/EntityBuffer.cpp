#include "core/EntityBuffer.h"

namespace cs2wall {

void EntityBuffer::publish(Frame& frame) {
  std::lock_guard lock(mutex_);
  frame.seq = nextSeq_++;
  slot_ = frame;
}

bool EntityBuffer::fetch(Frame& out, std::uint64_t& lastSeq) const {
  std::lock_guard lock(mutex_);
  if (slot_.seq == 0 || slot_.seq == lastSeq) return false;
  out = slot_;
  lastSeq = slot_.seq;
  return true;
}

}  // namespace cs2wall
