#pragma once
#include <Windows.h>
#include <d3d11.h>

namespace cs2wall::ui {

// Owns the Dear ImGui context plus the Win32 and DX11 backends. shutdown() is idempotent and
// runs from the destructor, so failed init and normal exit share one path.
class ImGuiLayer {
 public:
  ~ImGuiLayer() { shutdown(); }
  bool init(HWND hwnd, ID3D11Device* device, ID3D11DeviceContext* context);
  void shutdown();

  void newFrame();
  void render();  // ImGui::Render + draw into the currently bound render target

 private:
  bool contextCreated_ = false;
  bool win32Init_ = false;
  bool dx11Init_ = false;
};

}  // namespace cs2wall::ui
