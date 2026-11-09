#include "core/Log.h"

#include <cstdarg>
#include <cstdio>

#include <Windows.h>

namespace cs2wall {

void logf(const char* fmt, ...) {
  char buf[512];
  va_list args;
  va_start(args, fmt);
  const int n = std::vsnprintf(buf, sizeof(buf) - 2, fmt, args);
  va_end(args);
  if (n < 0) return;
  std::size_t len = static_cast<std::size_t>(n) < sizeof(buf) - 2 ? static_cast<std::size_t>(n)
                                                                    : sizeof(buf) - 3;
  buf[len++] = '\n';
  buf[len] = '\0';
  std::fputs(buf, stderr);
  OutputDebugStringA(buf);
}

}  // namespace cs2wall
