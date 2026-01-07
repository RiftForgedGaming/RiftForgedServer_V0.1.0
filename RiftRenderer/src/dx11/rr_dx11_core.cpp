//#include "pch.h"
//#include "include/RiftRenderer/rr_dx11.hpp"
//#include <filesystem>
//#include <fstream>
//#include "spdlog/spdlog.h"
//
//namespace rr {
//
//    // -----------------------------------------------------------------------------
//    // Resource Safety
//    // -----------------------------------------------------------------------------
//    template<typename T>
//    void SafeRelease(T*& ptr) {
//        if (ptr) {
//            ptr->Release();
//            ptr = nullptr;
//        }
//    }
//
//    // -----------------------------------------------------------------------------
//    // Lifecycle: Init & Shutdown
//    // -----------------------------------------------------------------------------
//
//    RendererDX11::RendererDX11() = default;
//
//    RendererDX11::~RendererDX11() {
//        // Pipeline State
//        SafeRelease(il_);
//        SafeRelease(vs_);
//        SafeRelease(ps_);
//        SafeRelease(rs_cullCW_);
//        SafeRelease(rs_flip_);
//        SafeRelease(dss_default_);
//        SafeRelease(sampLinear_);
//        SafeRelease(sampAniso_);
//
//        // Resources
//        SafeRelease(VB_);
//        SafeRelease(IB_);
//        SafeRelease(cbFrame_);
//        SafeRelease(bonesBuf_);
//        SafeRelease(bonesSRV_);
//
//        // Core DX11
//        SafeRelease(rtv_);
//        SafeRelease(ds_);
//        SafeRelease(dsv_);
//        SafeRelease(sc_);
//        SafeRelease(ctx_);
//        SafeRelease(dev_);
//    }
//
//    bool RendererDX11::init(const InitDX11& initDX) {
//        W_ = initDX.width;
//        H_ = initDX.height;
//
//        DXGI_SWAP_CHAIN_DESC sd{};
//        sd.BufferCount = 2;
//        sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
//        sd.BufferDesc.Width = (UINT)W_;
//        sd.BufferDesc.Height = (UINT)H_;
//        sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
//        sd.SampleDesc.Count = 1;
//        sd.OutputWindow = initDX.hwnd;
//        sd.Windowed = TRUE;
//        sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
//
//        D3D_FEATURE_LEVEL fl;
//        HRESULT hr = D3D11CreateDeviceAndSwapChain(
//            nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0,
//            nullptr, 0, D3D11_SDK_VERSION, &sd, &sc_, &dev_, &fl, &ctx_
//        );
//
//        if (FAILED(hr)) {
//            spdlog::error("[core] Failed to create D3D11 Device/Swapchain: 0x{:X}", (uint32_t)hr);
//            return false;
//        }
//
//        // Initialize Viewport and Render Targets
//        resize(W_, H_);
//
//        // Setup Default Rasterizer/Depth states
//        D3D11_RASTERIZER_DESC rd{};
//        rd.FillMode = D3D11_FILL_SOLID;
//        rd.CullMode = D3D11_CULL_BACK;
//        rd.DepthClipEnable = TRUE;
//        rd.FrontCounterClockwise = TRUE;
//        dev_->CreateRasterizerState(&rd, &rs_cullCW_);
//
//        D3D11_DEPTH_STENCIL_DESC dsd{};
//        dsd.DepthEnable = TRUE;
//        dsd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
//        dsd.DepthFunc = D3D11_COMPARISON_LESS;
//        dev_->CreateDepthStencilState(&dsd, &dss_default_);
//
//        return true;
//    }
//
//    // -----------------------------------------------------------------------------
//    // Frame Orchestration
//    // -----------------------------------------------------------------------------
//
//    void RendererDX11::resize(int w, int h) {
//        if (!dev_ || !sc_) return;
//        W_ = w; H_ = h;
//
//        SafeRelease(rtv_);
//        SafeRelease(ds_);
//        SafeRelease(dsv_);
//
//        sc_->ResizeBuffers(0, (UINT)W_, (UINT)H_, DXGI_FORMAT_UNKNOWN, 0);
//
//        ID3D11Texture2D* back = nullptr;
//        sc_->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)&back);
//        dev_->CreateRenderTargetView(back, nullptr, &rtv_);
//        SafeRelease(back);
//
//        D3D11_TEXTURE2D_DESC td{};
//        td.Width = (UINT)W_;
//        td.Height = (UINT)H_;
//        td.MipLevels = 1;
//        td.ArraySize = 1;
//        td.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
//        td.SampleDesc = { 1, 0 };
//        td.BindFlags = D3D11_BIND_DEPTH_STENCIL;
//        dev_->CreateTexture2D(&td, nullptr, &ds_);
//        dev_->CreateDepthStencilView(ds_, nullptr, &dsv_);
//    }
//
//    void RendererDX11::beginFrame(const float clear[4]) {
//        ctx_->OMSetRenderTargets(1, &rtv_, dsv_);
//        ctx_->ClearRenderTargetView(rtv_, clear);
//        ctx_->ClearDepthStencilView(dsv_, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1.0f, 0);
//
//        D3D11_VIEWPORT vp{ 0.0f, 0.0f, (float)W_, (float)H_, 0.0f, 1.0f };
//        ctx_->RSSetViewports(1, &vp);
//    }
//
//    void RendererDX11::endFrame() {
//        sc_->Present(vsync_ ? 1 : 0, 0);
//    }
//
//    // -----------------------------------------------------------------------------
//    // Runtime State Mapping
//    // -----------------------------------------------------------------------------
//
//    void RendererDX11::drawMesh() {
//        if (!VB_ || !IB_ || gpuParts_.empty()) return;
//
//        UINT stride = 64; // Matches VSkinned / BindVertex
//        UINT offset = 0;
//        ctx_->IASetVertexBuffers(0, 1, &VB_, &stride, &offset);
//        ctx_->IASetIndexBuffer(IB_, DXGI_FORMAT_R32_UINT, 0);
//        ctx_->IASetInputLayout(il_);
//        ctx_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
//
//        ctx_->VSSetShader(vs_, nullptr, 0);
//        ctx_->PSSetShader(ps_, nullptr, 0);
//        ctx_->VSSetConstantBuffers(0, 1, &cbFrame_);
//        ctx_->VSSetShaderResources(0, 1, &bonesSRV_);
//
//        ctx_->RSSetState(rs_cullCW_);
//        ctx_->OMSetDepthStencilState(dss_default_, 0);
//
//        for (const auto& part : gpuParts_) {
//            // Architecture: Per-part draw call logic
//            // This is where we would bind part-specific material or node transforms
//            ctx_->DrawIndexed(part.indexCount, part.startIndex, 0);
//        }
//    }
//
//    // -----------------------------------------------------------------------------
//    // Helper: File Loader
//    // -----------------------------------------------------------------------------
//
//    bool RendererDX11::readFile(const std::wstring& path, std::vector<uint8_t>& out) {
//        std::ifstream is(path, std::ios::binary | std::ios::ate);
//        if (!is.is_open()) return false;
//        auto size = is.tellg();
//        out.resize((size_t)size);
//        is.seekg(0, std::ios::beg);
//        is.read((char*)out.data(), size);
//        return true;
//    }
//
//} // namespace rr