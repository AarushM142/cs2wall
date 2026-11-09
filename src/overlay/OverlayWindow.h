#pragma once
#include <Windows.h>

namespace cs2wall {

// Transparent, borderless, topmost, click-through Win32 window that is kept glued to the
// game window's client area. Owns its HWND and window class.
class OverlayWindow {
 public:
  OverlayWindow() = default;
  ~OverlayWindow();
  OverlayWindow(const OverlayWindow&) = delete;
  OverlayWindow& operator=(const OverlayWindow&) = delete;

  bool create(HINSTANCE instance);
  HWND hwnd() const { return hwnd_; }

  // Moves/resizes the overlay onto `game`'s client area. Returns true if the size changed.
  bool fitTo(HWND game);
  void show(bool visible);
  bool isShown() const { return shown_; }

  // Interactive: receives mouse input and can take focus (menu open).
  // Not interactive: click-through, never activates (ESP only).
  void setInteractive(bool interactive, HWND gameToRefocus);

  int width() const { return width_; }
  int height() const { return height_; }
  bool closeRequested() const { return closeRequested_; }

 private:
  static LRESULT CALLBACK wndProc(HWND, UINT, WPARAM, LPARAM);

  HWND hwnd_ = nullptr;
  HINSTANCE instance_ = nullptr;
  bool classRegistered_ = false;
  bool shown_ = false;
  bool interactive_ = false;
  bool closeRequested_ = false;
  int x_ = 0, y_ = 0, width_ = 0, height_ = 0;
};

}  // namespace cs2wall
