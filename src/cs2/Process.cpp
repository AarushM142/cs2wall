#include "cs2/Process.h"

#include <cwchar>

#include <TlHelp32.h>

namespace cs2wall::cs2 {

bool Process::attach(const wchar_t* exeName) {
  detach();
  HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
  if (snap == INVALID_HANDLE_VALUE) return false;

  DWORD found = 0;
  PROCESSENTRY32W pe{};
  pe.dwSize = sizeof(pe);
  if (Process32FirstW(snap, &pe)) {
    do {
      if (_wcsicmp(pe.szExeFile, exeName) == 0) {
        found = pe.th32ProcessID;
        break;
      }
    } while (Process32NextW(snap, &pe));
  }
  CloseHandle(snap);
  if (!found) return false;

  HANDLE h = OpenProcess(PROCESS_VM_READ | PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, found);
  if (!h) return false;
  handle_ = h;
  pid_ = found;
  return true;
}

void Process::detach() {
  if (handle_) CloseHandle(handle_);
  handle_ = nullptr;
  pid_ = 0;
}

bool Process::stillRunning() const {
  return handle_ && WaitForSingleObject(handle_, 0) == WAIT_TIMEOUT;
}

bool Process::findModule(const wchar_t* name, ModuleInfo& out) const {
  if (!pid_) return false;
  HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid_);
  if (snap == INVALID_HANDLE_VALUE) return false;
  bool ok = false;
  MODULEENTRY32W me{};
  me.dwSize = sizeof(me);
  if (Module32FirstW(snap, &me)) {
    do {
      if (_wcsicmp(me.szModule, name) == 0) {
        out.base = reinterpret_cast<std::uintptr_t>(me.modBaseAddr);
        out.size = me.modBaseSize;
        ok = true;
        break;
      }
    } while (Module32NextW(snap, &me));
  }
  CloseHandle(snap);
  if (!ok) return false;

  // Module identity: it must start with the PE "MZ" magic.
  unsigned char mz[2] = {};
  return read(out.base, mz, sizeof(mz)) && mz[0] == 'M' && mz[1] == 'Z';
}

bool Process::read(std::uintptr_t addr, void* dst, std::size_t n) const {
  if (!handle_ || n == 0 || !isUserPointer(addr)) return false;
  SIZE_T got = 0;
  return ReadProcessMemory(handle_, reinterpret_cast<LPCVOID>(addr), dst, n, &got) && got == n;
}

bool Process::readString(std::uintptr_t addr, char* buf, std::size_t cap) const {
  if (cap == 0) return false;
  buf[0] = '\0';
  // Page-bounded chunks so a string ending near unmapped memory is still readable.
  std::size_t total = 0;
  while (total < cap - 1) {
    const std::size_t pageLeft = 4096 - ((addr + total) & 4095);
    const std::size_t chunk = pageLeft < (cap - 1 - total) ? pageLeft : (cap - 1 - total);
    if (!read(addr + total, buf + total, chunk)) break;
    for (std::size_t i = 0; i < chunk; ++i) {
      if (buf[total + i] == '\0') return true;
    }
    total += chunk;
  }
  buf[total] = '\0';
  return total > 0;
}

namespace {
struct FindCtx {
  DWORD pid;
  HWND best;
  long long bestArea;
};

BOOL CALLBACK enumProc(HWND hwnd, LPARAM lp) {
  auto* ctx = reinterpret_cast<FindCtx*>(lp);
  DWORD pid = 0;
  GetWindowThreadProcessId(hwnd, &pid);
  if (pid != ctx->pid || !IsWindowVisible(hwnd) || GetWindow(hwnd, GW_OWNER) != nullptr) return TRUE;
  RECT rc{};
  if (!GetClientRect(hwnd, &rc)) return TRUE;
  const long long area = static_cast<long long>(rc.right) * rc.bottom;
  if (area > ctx->bestArea) {
    ctx->bestArea = area;
    ctx->best = hwnd;
  }
  return TRUE;
}
}  // namespace

HWND findMainWindow(DWORD pid) {
  FindCtx ctx{pid, nullptr, 0};
  EnumWindows(enumProc, reinterpret_cast<LPARAM>(&ctx));
  return ctx.best;
}

}  // namespace cs2wall::cs2
