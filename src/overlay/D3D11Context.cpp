#include "overlay/D3D11Context.h"

#include "core/Log.h"

namespace cs2wall {

using Microsoft::WRL::ComPtr;

bool D3D11Context::create(HWND hwnd, int width, int height) {
  release();
  deviceLost_ = false;

  DXGI_SWAP_CHAIN_DESC sd{};
  sd.BufferCount = 2;
  sd.BufferDesc.Width = static_cast<UINT>(width);
  sd.BufferDesc.Height = static_cast<UINT>(height);
  sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
  sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
  sd.OutputWindow = hwnd;
  sd.SampleDesc.Count = 1;
  sd.Windowed = TRUE;
  sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;  // blt model: DWM honours the back buffer alpha

  const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0};
  D3D_FEATURE_LEVEL got{};
  HRESULT hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, levels, 2,
                                             D3D11_SDK_VERSION, &sd, &swapChain_, &device_, &got, &context_);
  if (FAILED(hr)) {
    logf("D3D11CreateDeviceAndSwapChain failed: 0x%08lx", static_cast<unsigned long>(hr));
    release();
    return false;
  }
  // The overlay must never grab Alt+Enter / fullscreen from the game.
  ComPtr<IDXGIDevice> dxgiDevice;
  ComPtr<IDXGIAdapter> adapter;
  ComPtr<IDXGIFactory> factory;
  if (SUCCEEDED(device_.As(&dxgiDevice)) && SUCCEEDED(dxgiDevice->GetAdapter(&adapter)) &&
      SUCCEEDED(adapter->GetParent(IID_PPV_ARGS(&factory))))
    factory->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER | DXGI_MWA_NO_WINDOW_CHANGES);

  if (!createRenderTarget()) {
    release();
    return false;
  }
  return true;
}

void D3D11Context::release() {
  rtv_.Reset();
  swapChain_.Reset();
  if (context_) context_->ClearState();
  context_.Reset();
  device_.Reset();
}

bool D3D11Context::createRenderTarget() {
  ComPtr<ID3D11Texture2D> backBuffer;
  if (FAILED(swapChain_->GetBuffer(0, IID_PPV_ARGS(&backBuffer)))) return false;
  return SUCCEEDED(device_->CreateRenderTargetView(backBuffer.Get(), nullptr, &rtv_));
}

bool D3D11Context::resize(int width, int height) {
  if (!swapChain_ || width <= 0 || height <= 0) return false;
  rtv_.Reset();
  const HRESULT hr = swapChain_->ResizeBuffers(0, static_cast<UINT>(width), static_cast<UINT>(height),
                                               DXGI_FORMAT_UNKNOWN, 0);
  if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET) {
    deviceLost_ = true;
    return false;
  }
  if (FAILED(hr)) {
    logf("ResizeBuffers failed: 0x%08lx", static_cast<unsigned long>(hr));
    return false;
  }
  return createRenderTarget();
}

void D3D11Context::beginFrame() {
  if (!rtv_) return;
  const float clear[4] = {0.0f, 0.0f, 0.0f, 0.0f};
  ID3D11RenderTargetView* targets[] = {rtv_.Get()};
  context_->OMSetRenderTargets(1, targets, nullptr);
  context_->ClearRenderTargetView(rtv_.Get(), clear);
}

bool D3D11Context::present() {
  if (!swapChain_) return false;
  const HRESULT hr = swapChain_->Present(0, 0);  // pacing is done by FrameLimiter
  if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET) {
    deviceLost_ = true;
    return false;
  }
  return SUCCEEDED(hr);
}

}  // namespace cs2wall
