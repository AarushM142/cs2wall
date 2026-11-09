#include "ui/ImGuiLayer.h"

#include <imgui.h>
#include <imgui_impl_dx11.h>
#include <imgui_impl_win32.h>

namespace cs2wall::ui {

bool ImGuiLayer::init(HWND hwnd, ID3D11Device* device, ID3D11DeviceContext* context) {
  shutdown();
  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  contextCreated_ = true;
  ImGui::GetIO().IniFilename = nullptr;  // no imgui.ini next to the exe
  ImGui::StyleColorsDark();

  win32Init_ = ImGui_ImplWin32_Init(hwnd);
  dx11Init_ = win32Init_ && ImGui_ImplDX11_Init(device, context);
  if (!dx11Init_) {
    shutdown();
    return false;
  }
  return true;
}

void ImGuiLayer::shutdown() {
  if (dx11Init_) ImGui_ImplDX11_Shutdown();
  if (win32Init_) ImGui_ImplWin32_Shutdown();
  if (contextCreated_) ImGui::DestroyContext();
  dx11Init_ = win32Init_ = contextCreated_ = false;
}

void ImGuiLayer::newFrame() {
  ImGui_ImplDX11_NewFrame();
  ImGui_ImplWin32_NewFrame();
  ImGui::NewFrame();
}

void ImGuiLayer::render() {
  ImGui::Render();
  ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
}

}  // namespace cs2wall::ui
