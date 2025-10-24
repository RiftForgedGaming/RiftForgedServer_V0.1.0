#define NOMINMAX
#include "pch.h"
#include <d3d11.h>
#include <dxgi.h>
#include <wrl/client.h>

#include "../../include/RiftRenderer/rr_renderer.hpp"
#include "../../include/RiftRenderer/rr_device.hpp"
#include "../../include/RiftRenderer/rr_command.hpp"
#include "../../include/RiftRenderer/rr_profiler.hpp"
#include "../../include/RiftRenderer/rr_framegraph.hpp"
#include "../../include/RiftRenderer/rr_backend_d3d11.hpp"

using Microsoft::WRL::ComPtr;

namespace rr {

    class Dev11 final : public Device {
    public:
        Result Init(const WindowDesc& wd) {
            hwnd_ = static_cast<HWND>(wd.hwnd);
            vsync_ = wd.vsync;

            UINT flags = 0;
#if defined(_DEBUG)
            flags |= D3D11_CREATE_DEVICE_DEBUG;
#endif

            // Create device + immediate context
            D3D_FEATURE_LEVEL fl{};
            if (FAILED(D3D11CreateDevice(
                nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags,
                nullptr, 0, D3D11_SDK_VERSION, &dev_, &fl, &ctx_))) {
                return Result::Failed;
            }

            // Create swap chain via DXGI factory
            ComPtr<IDXGIDevice>  dxgiDev; dev_.As(&dxgiDev);
            ComPtr<IDXGIAdapter> ad;      dxgiDev->GetAdapter(&ad);
            ComPtr<IDXGIFactory> fa;      ad->GetParent(__uuidof(IDXGIFactory), &fa);

            DXGI_SWAP_CHAIN_DESC sd{};
            sd.BufferCount = 2;
            sd.BufferDesc.Width = wd.width;
            sd.BufferDesc.Height = wd.height;
            sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            sd.BufferDesc.RefreshRate = { wd.vsync ? 60u : 0u, 1u };
            sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
            sd.OutputWindow = hwnd_;
            sd.SampleDesc.Count = 1;
            sd.Windowed = TRUE;
            sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

            if (FAILED(fa->CreateSwapChain(dev_.Get(), &sd, &swap_))) {
                return Result::Failed;
            }

            return RecreateRT(wd.width, wd.height);
        }

        void Destroy() override {
            ctx_->OMSetRenderTargets(0, nullptr, nullptr);
            rtv_.Reset(); dsv_.Reset(); depth_.Reset();
            swap_.Reset(); ctx_.Reset(); dev_.Reset();
            delete this;
        }

        void Resize(uint32_t w, uint32_t h) override {
            if (!swap_) return;
            ctx_->OMSetRenderTargets(0, nullptr, nullptr);
            rtv_.Reset(); dsv_.Reset(); depth_.Reset();
            swap_->ResizeBuffers(0, 0, 0, DXGI_FORMAT_UNKNOWN, 0);
            RecreateRT(w, h);
        }

        void BeginFrame(float r, float g, float b, float a) override {
            const float clr[4] = { r,g,b,a };
            ctx_->OMSetRenderTargets(1, rtv_.GetAddressOf(), dsv_.Get());
            D3D11_VIEWPORT vp{ 0,0,(FLOAT)bbW_,(FLOAT)bbH_,0.0f,1.0f };
            ctx_->RSSetViewports(1, &vp);
            ctx_->ClearRenderTargetView(rtv_.Get(), clr);
            if (dsv_) ctx_->ClearDepthStencilView(dsv_.Get(), D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1.0f, 0);
        }

        void EndFrame() override { swap_->Present(vsync_ ? 1 : 0, 0); }

        Extent2D BackbufferSize() const override { return { bbW_, bbH_ }; }

        // backend accessors used by other TUs
        ID3D11Device* Dev() const { return dev_.Get(); }
        ID3D11DeviceContext* Ctx() const { return ctx_.Get(); }

    private:
        Result RecreateRT(uint32_t w, uint32_t h) {
            bbW_ = w; bbH_ = h;

            ComPtr<ID3D11Texture2D> back;
            if (FAILED(swap_->GetBuffer(0, __uuidof(ID3D11Texture2D), &back))) return Result::Failed;
            if (FAILED(dev_->CreateRenderTargetView(back.Get(), nullptr, &rtv_))) return Result::Failed;

            D3D11_TEXTURE2D_DESC ds{};
            ds.Width = w; ds.Height = h;
            ds.MipLevels = 1; ds.ArraySize = 1;
            ds.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
            ds.SampleDesc.Count = 1;
            ds.Usage = D3D11_USAGE_DEFAULT;
            ds.BindFlags = D3D11_BIND_DEPTH_STENCIL;

            if (FAILED(dev_->CreateTexture2D(&ds, nullptr, &depth_))) return Result::Failed;
            if (FAILED(dev_->CreateDepthStencilView(depth_.Get(), nullptr, &dsv_))) return Result::Failed;

            return Result::Ok;
        }

        // state
        ComPtr<ID3D11Device>           dev_;
        ComPtr<ID3D11DeviceContext>    ctx_;
        ComPtr<IDXGISwapChain>         swap_;
        ComPtr<ID3D11RenderTargetView> rtv_;
        ComPtr<ID3D11DepthStencilView> dsv_;
        ComPtr<ID3D11Texture2D>        depth_;

        HWND     hwnd_ = nullptr;
        bool     vsync_ = true;
        uint32_t bbW_ = 0, bbH_ = 0;
    };

    // ---- required factories (Device/Renderer) ----

    class Renderer11 final : public Renderer {
    public:
        Result Init(const RendererDesc& rd) {
            dev_ = new Dev11();
            if (dev_->Init(rd.window) != Result::Ok) return Result::Failed;
            if (CreateCommandList(dev_, &imm_) != Result::Ok) return Result::Failed;
            CreateProfiler(dev_, &prof_);     // stub ok
            CreateFrameGraph(dev_, &fg_);     // stub ok
            return Result::Ok;
        }
        void Destroy() override {
            if (imm_) { imm_->Destroy();  imm_ = nullptr; }
            if (prof_) { prof_->Destroy(); prof_ = nullptr; }
            if (fg_) { fg_->Destroy();   fg_ = nullptr; }
            if (dev_) { dev_->Destroy();  dev_ = nullptr; }
            delete this;
        }
        Device* GetDevice()     override { return dev_; }
        FrameGraph* GetFrameGraph() override { return fg_; }
        Profiler* GetProfiler()   override { return prof_; }
        CommandList* GetImmediate()  override { return imm_; }

    private:
        Dev11* dev_ = nullptr;
        CommandList* imm_ = nullptr;
        Profiler* prof_ = nullptr;
        FrameGraph* fg_ = nullptr;
    };

    Result Device::Create(const WindowDesc& wd, Device** out) {
        auto* d = new Dev11();
        if (d->Init(wd) != Result::Ok) { d->Destroy(); return Result::Failed; }
        *out = d; return Result::Ok;
    }

    Result Renderer::Create(const RendererDesc& rd, Renderer** out) {
        auto* r = new Renderer11();
        if (r->Init(rd) != Result::Ok) { r->Destroy(); return Result::Failed; }
        *out = r; return Result::Ok;
    }

    // ---- D3D11 native getters ----
    namespace d3d11 {
        RR_API ID3D11Device* GetDevice(Device* d) {
            return static_cast<Dev11*>(d)->Dev();
        }
        RR_API ID3D11DeviceContext* GetContext(Device* d) {
            return static_cast<Dev11*>(d)->Ctx();
        }
    } // namespace d3d11

} // namespace rr
