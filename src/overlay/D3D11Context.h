#pragma once
#include <Windows.h>
#include <d3d11.h>
#include <dxgi.h>
#include <wrl/client.h>

namespace cs2wall {

// D3D11 device + swap chain for the overlay window. Everything is released in the destructor
// (ComPtr). Device loss is reported through deviceLost(); the owner recreates the context.
class D3D11Context {
 public:
  bool create(HWND hwnd, int width, int height);
  void release();
  ~D3D11Context() { release(); }

  bool resize(int width, int height);

  // Binds the back buffer and clears it to fully transparent black.
  void beginFrame();
  // Returns false if the device was removed/reset (deviceLost() becomes true).
  bool present();

  bool deviceLost() const { return deviceLost_; }
  ID3D11Device* device() const { return device_.Get(); }
  ID3D11DeviceContext* context() const { return context_.Get(); }

 private:
  bool createRenderTarget();

  Microsoft::WRL::ComPtr<ID3D11Device> device_;
  Microsoft::WRL::ComPtr<ID3D11DeviceContext> context_;
  Microsoft::WRL::ComPtr<IDXGISwapChain> swapChain_;
  Microsoft::WRL::ComPtr<ID3D11RenderTargetView> rtv_;
  bool deviceLost_ = false;
};

}  // namespace cs2wall
