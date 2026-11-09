#include "overlay/OverlayWindow.h"

#include <dwmapi.h>

#include <imgui.h>
#include <imgui_impl_win32.h>

#include "core/Log.h"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

namespace cs2wall {

namespace {
constexpr wchar_t kClassName[] = L"cs2wall_overlay";
constexpr LONG_PTR kPassiveExStyle =
    WS_EX_TOPMOST | WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT;
constexpr LONG_PTR kInteractiveExStyle = WS_EX_TOPMOST | WS_EX_LAYERED | WS_EX_TOOLWINDOW;
}  // namespace

OverlayWindow::~OverlayWindow() {
  if (hwnd_) DestroyWindow(hwnd_);
  if (classRegistered_) UnregisterClassW(kClassName, instance_);
}

bool OverlayWindow::create(HINSTANCE instance) {
  instance_ = instance;
  WNDCLASSEXW wc{};
  wc.cbSize = sizeof(wc);
  wc.lpfnWndProc = &OverlayWindow::wndProc;
  wc.hInstance = instance;
  wc.lpszClassName = kClassName;
  wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  if (!RegisterClassExW(&wc)) {
    logf("RegisterClassEx failed (%lu)", GetLastError());
    return false;
  }
  classRegistered_ = true;

  x_ = 0;
  y_ = 0;
  width_ = GetSystemMetrics(SM_CXSCREEN);
  height_ = GetSystemMetrics(SM_CYSCREEN);
  hwnd_ = CreateWindowExW(static_cast<DWORD>(kPassiveExStyle), kClassName, L"cs2wall overlay", WS_POPUP, x_, y_,
                          width_, height_, nullptr, nullptr, instance, this);
  if (!hwnd_) {
    logf("CreateWindowEx failed (%lu)", GetLastError());
    return false;
  }

  // Layered window with full opacity, then let DWM treat the client area as glass so the
  // D3D11 back buffer's alpha channel decides what is see-through.
  SetLayeredWindowAttributes(hwnd_, 0, 255, LWA_ALPHA);
  const MARGINS margins{-1, -1, -1, -1};
  if (FAILED(DwmExtendFrameIntoClientArea(hwnd_, &margins))) {
    logf("DwmExtendFrameIntoClientArea failed: overlay may render opaque");
    return false;
  }
  return true;
}

bool OverlayWindow::fitTo(HWND game) {
  RECT rc{};
  if (!game || !GetClientRect(game, &rc)) return false;
  POINT origin{0, 0};
  if (!ClientToScreen(game, &origin)) return false;
  const int w = rc.right - rc.left;
  const int h = rc.bottom - rc.top;
  if (w <= 0 || h <= 0) return false;
  if (origin.x == x_ && origin.y == y_ && w == width_ && h == height_) return false;

  const bool sizeChanged = (w != width_ || h != height_);
  x_ = origin.x;
  y_ = origin.y;
  width_ = w;
  height_ = h;
  SetWindowPos(hwnd_, HWND_TOPMOST, x_, y_, width_, height_, SWP_NOACTIVATE);
  return sizeChanged;
}

void OverlayWindow::show(bool visible) {
  if (visible == shown_) return;
  shown_ = visible;
  ShowWindow(hwnd_, visible ? SW_SHOWNOACTIVATE : SW_HIDE);
}

void OverlayWindow::setInteractive(bool interactive, HWND gameToRefocus) {
  if (interactive == interactive_) return;
  interactive_ = interactive;
  SetWindowLongPtrW(hwnd_, GWL_EXSTYLE, interactive ? kInteractiveExStyle : kPassiveExStyle);
  SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0,
               SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_FRAMECHANGED);

  // The hotkey is polled, so this process has no input claim on the foreground. Attaching to the
  // current foreground thread's input queue is the standard way to allow the switch.
  HWND target = interactive ? hwnd_ : gameToRefocus;
  if (!target) return;
  const HWND fg = GetForegroundWindow();
  const DWORD fgThread = fg ? GetWindowThreadProcessId(fg, nullptr) : 0;
  const DWORD thisThread = GetCurrentThreadId();
  const bool attached = fgThread && fgThread != thisThread && AttachThreadInput(thisThread, fgThread, TRUE);
  SetForegroundWindow(target);
  if (attached) AttachThreadInput(thisThread, fgThread, FALSE);
}

LRESULT CALLBACK OverlayWindow::wndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  if (msg == WM_NCCREATE) {
    auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
  }
  auto* self = reinterpret_cast<OverlayWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));

  if (ImGui::GetCurrentContext() && ImGui_ImplWin32_WndProcHandler(hwnd, msg, wp, lp)) return TRUE;

  switch (msg) {
    case WM_CLOSE:
      if (self) self->closeRequested_ = true;
      return 0;
    case WM_ERASEBKGND:
      return 1;
    case WM_DESTROY:
      return 0;
  }
  return DefWindowProcW(hwnd, msg, wp, lp);
}

}  // namespace cs2wall
