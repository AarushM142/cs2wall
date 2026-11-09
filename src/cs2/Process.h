#pragma once
#include <cstddef>
#include <cstdint>

#include <Windows.h>

namespace cs2wall::cs2 {

struct ModuleInfo {
  std::uintptr_t base = 0;
  std::size_t size = 0;
  bool contains(std::uintptr_t addr, std::size_t len = 1) const {
    return addr >= base && len <= size && addr - base <= size - len;
  }
};

// Plausible user-mode pointer: rejects null, tiny values and anything above the canonical
// 47-bit user range.
inline bool isUserPointer(std::uint64_t p) { return p >= 0x10000 && p < 0x00007FFFFFFF0000ull; }

// Read-only handle to a target process. All reads are all-or-nothing: a partial copy is a failure.
class Process {
 public:
  Process() = default;
  ~Process() { detach(); }
  Process(const Process&) = delete;
  Process& operator=(const Process&) = delete;

  bool attach(const wchar_t* exeName);  // false if the process is not running / cannot be opened
  void detach();
  bool isOpen() const { return handle_ != nullptr; }
  bool stillRunning() const;
  DWORD pid() const { return pid_; }

  bool findModule(const wchar_t* name, ModuleInfo& out) const;
  bool read(std::uintptr_t addr, void* dst, std::size_t n) const;

  template <class T>
  bool read(std::uintptr_t addr, T& out) const {
    return read(addr, &out, sizeof(T));
  }
  template <class T>
  T readOr(std::uintptr_t addr, T fallback) const {
    T v;
    return read(addr, v) ? v : fallback;
  }

  // Reads up to cap-1 bytes and NUL-terminates. Returns false if nothing could be read.
  bool readString(std::uintptr_t addr, char* buf, std::size_t cap) const;

 private:
  HANDLE handle_ = nullptr;
  DWORD pid_ = 0;
};

// Largest visible, unowned top-level window of a process (the game window), or nullptr.
HWND findMainWindow(DWORD pid);

}  // namespace cs2wall::cs2
