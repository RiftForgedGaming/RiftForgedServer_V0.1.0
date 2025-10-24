#include "pch.h"

#include <d3d11.h>
#include <d3d11shader.h>   // <-- add this: reflection interfaces
#include <d3dcompiler.h> 
#include <wrl/client.h>
#include <vector>
#include <cstdint>
#include <cstring>
#include <algorithm>

#include "../../include/RiftRenderer/rr_types.hpp"
#include "../../include/RiftRenderer/rr_device.hpp"
#include "../../include/RiftRenderer/rr_shader.hpp"
#include "../../include/RiftRenderer/rr_buffer.hpp"
#include "../../include/RiftRenderer/rr_pipeline.hpp"
#include "../../include/RiftRenderer/rr_command.hpp"
#include "../../include/RiftRenderer/rr_framegraph.hpp"
#include "../../include/RiftRenderer/rr_profiler.hpp"
#include "../../include/RiftRenderer/rr_texture.hpp"
#include "../../include/RiftRenderer/rr_backend_d3d11.hpp"

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "d3dcompiler.lib")

using Microsoft::WRL::ComPtr;

namespace rr {

    // ==================================================
    // Shader
    // ==================================================
    class Shader11 final : public Shader {
    public:
        ShaderStage stage{};
        ComPtr<ID3D11VertexShader> vs;
        ComPtr<ID3D11PixelShader>  ps;
        std::vector<uint8_t>       bc; // VS bytecode for input layout reflection

        void Destroy() override { delete this; }
    };

    RR_API Result CreateShader(Device* dev, const ShaderDesc& sd, Shader** out) {
        auto* s = new Shader11();
        s->stage = sd.stage;
        ID3D11Device* d = d3d11::GetDevice(dev);

        if (sd.stage == ShaderStage::VS) {
            s->bc.assign((const uint8_t*)sd.bytecode, (const uint8_t*)sd.bytecode + sd.size);
            if (FAILED(d->CreateVertexShader(sd.bytecode, sd.size, nullptr, &s->vs))) { delete s; return Result::Failed; }
        }
        else if (sd.stage == ShaderStage::PS) {
            if (FAILED(d->CreatePixelShader(sd.bytecode, sd.size, nullptr, &s->ps))) { delete s; return Result::Failed; }
        }
        else {
            delete s; return Result::Unsupported;
        }

        *out = s; return Result::Ok;
    }

    RR_API Result LoadCSO(Device* dev, const char* path, ShaderStage st, Shader** out) {
        FILE* f = nullptr;
#if defined(_MSC_VER)
        fopen_s(&f, path, "rb");
#else
        f = fopen(path, "rb");
#endif
        if (!f) return Result::NotFound;
        fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
        std::vector<uint8_t> bytes((size_t)n);
        fread(bytes.data(), 1, (size_t)n, f); fclose(f);
        ShaderDesc sd{ bytes.data(), (size_t)n, st };
        return CreateShader(dev, sd, out);
    }

    // ==================================================
    // Buffer (+ Structured SRV for palette)
    // ==================================================
    class Buffer11 final : public Buffer {
    public:
        BufferKind kind{}; Usage usage{}; UINT stride{}; bool hasSRV = false, hasUAV = false;
        ComPtr<ID3D11Buffer> buf;
        ComPtr<ID3D11ShaderResourceView> srv;
        Device* devRef = nullptr;

        void Destroy() override { delete this; }

        Result Update(const void* data, size_t size, size_t offset = 0) override {
            auto* ctx = d3d11::GetContext(devRef);
            if (usage == Usage::Dynamic) {
                D3D11_MAPPED_SUBRESOURCE m{};
                if (FAILED(ctx->Map(buf.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) return Result::Failed;
                std::memcpy((uint8_t*)m.pData + offset, data, size);
                ctx->Unmap(buf.Get(), 0);
                return Result::Ok;
            }
            else {
                ctx->UpdateSubresource(buf.Get(), 0, nullptr, data, 0, 0);
                return Result::Ok;
            }
        }

        Handle Native() const override { return (Handle)(uintptr_t)buf.Get(); }
    };
    // add near the top of the file (next to other helpers)
    static DXGI_FORMAT MapFormat(rr::Format f) {
        using F = rr::Format;
        switch (f) {
        case F::Unknown:                return DXGI_FORMAT_UNKNOWN;
        case F::RGBA8_UNORM:            return DXGI_FORMAT_R8G8B8A8_UNORM;
        case F::BGRA8_UNORM:            return DXGI_FORMAT_B8G8R8A8_UNORM;
        case F::D24S8:                  return DXGI_FORMAT_D24_UNORM_S8_UINT;
        case F::R32_FLOAT:              return DXGI_FORMAT_R32_FLOAT;
        case F::R32G32_FLOAT:           return DXGI_FORMAT_R32G32_FLOAT;
        case F::R32G32B32_FLOAT:        return DXGI_FORMAT_R32G32B32_FLOAT;
        case F::R32G32G32G32_FLOAT:     return DXGI_FORMAT_R32G32B32A32_FLOAT;  // <-- new
        case F::R32_UINT:               return DXGI_FORMAT_R32_UINT;
        case F::R32G32_UINT:            return DXGI_FORMAT_R32G32_UINT;         // <-- new
        default:                        return DXGI_FORMAT_UNKNOWN;
        }
    }

    static DXGI_FORMAT mapIndexFmt(Format fmt) {
        return (fmt == Format::R32_UINT) ? DXGI_FORMAT_R32_UINT : DXGI_FORMAT_R16_UINT;
    }

    RR_API Result CreateBuffer(Device* dev, const BufferDesc& bd, Buffer** out) {
        ID3D11Device* d = d3d11::GetDevice(dev);

        auto* b = new Buffer11();
        b->kind = bd.kind; b->usage = bd.usage; b->stride = bd.stride; b->devRef = dev;

        D3D11_BUFFER_DESC desc{};
        desc.ByteWidth = (UINT)bd.byteSize;
        desc.Usage = (bd.usage == Usage::Dynamic) ? D3D11_USAGE_DYNAMIC : D3D11_USAGE_DEFAULT;
        desc.CPUAccessFlags = (bd.usage == Usage::Dynamic) ? D3D11_CPU_ACCESS_WRITE : 0;

        switch (bd.kind) {
        case BufferKind::Vertex:   desc.BindFlags = D3D11_BIND_VERTEX_BUFFER; break;
        case BufferKind::Index:    desc.BindFlags = D3D11_BIND_INDEX_BUFFER;  break;
        case BufferKind::Constant: desc.BindFlags = D3D11_BIND_CONSTANT_BUFFER; desc.ByteWidth = (desc.ByteWidth + 15) & ~15; break;
        case BufferKind::Structured:
            desc.BindFlags = D3D11_BIND_SHADER_RESOURCE | (bd.uav ? D3D11_BIND_UNORDERED_ACCESS : 0);
            desc.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
            desc.StructureByteStride = bd.stride ? bd.stride : 16;
            b->hasSRV = bd.srv || true;          // allow SRV on structured buffers
            b->hasUAV = bd.uav;
            break;
        }
        if (bd.srv && (desc.BindFlags & D3D11_BIND_SHADER_RESOURCE) == 0)
            desc.BindFlags |= D3D11_BIND_SHADER_RESOURCE;

        D3D11_SUBRESOURCE_DATA init{}, * pInit = nullptr;
        if (bd.initialData) { init.pSysMem = bd.initialData; pInit = &init; }

        if (FAILED(d->CreateBuffer(&desc, pInit, &b->buf))) { delete b; return Result::Failed; }

        if (b->hasSRV) {
            D3D11_SHADER_RESOURCE_VIEW_DESC sv{};
            sv.Format = DXGI_FORMAT_UNKNOWN;
            sv.ViewDimension = D3D11_SRV_DIMENSION_BUFFEREX;
            sv.BufferEx.FirstElement = 0;
            sv.BufferEx.NumElements = desc.StructureByteStride ? (desc.ByteWidth / desc.StructureByteStride) : 0;
            if (FAILED(d->CreateShaderResourceView(b->buf.Get(), &sv, &b->srv))) { delete b; return Result::Failed; }
        }

        *out = b; return Result::Ok;
    }

    // ==================================================
    // Pipeline (VS reflection → input layout)
    // ==================================================
    class Pipeline11 final : public Pipeline {
    public:
        ComPtr<ID3D11VertexShader> vs;
        ComPtr<ID3D11PixelShader>  ps;
        ComPtr<ID3D11InputLayout>  il;
        ComPtr<ID3D11RasterizerState> rs;
        ComPtr<ID3D11DepthStencilState> dss;
        ComPtr<ID3D11BlendState>   bs;
        D3D11_PRIMITIVE_TOPOLOGY   topo{ D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST };
        void Destroy() override { delete this; }
    };

    static D3D11_PRIMITIVE_TOPOLOGY mapTopo(Topology t) {
        return (t == Topology::Lines) ? D3D11_PRIMITIVE_TOPOLOGY_LINELIST
            : D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
    }

    static HRESULT createILFromVS(ID3D11Device* dev, const void* vsBlob, size_t vsSize, ID3D11InputLayout** outIL) {
        ComPtr<ID3D11ShaderReflection> refl;
        if (FAILED(D3DReflect(vsBlob, vsSize, IID_ID3D11ShaderReflection, &refl))) return E_FAIL;

        D3D11_SHADER_DESC sd{}; refl->GetDesc(&sd);

        std::vector<D3D11_INPUT_ELEMENT_DESC> elems; elems.reserve(sd.InputParameters);

        auto explicitOffset = [](const D3D11_SIGNATURE_PARAMETER_DESC& spd)->UINT {
            if (_stricmp(spd.SemanticName, "POSITION") == 0 && spd.SemanticIndex == 0) return  0;
            if (_stricmp(spd.SemanticName, "NORMAL") == 0 && spd.SemanticIndex == 0) return 12;
            if (_stricmp(spd.SemanticName, "TEXCOORD") == 0 && spd.SemanticIndex == 0) return 24;
            if (_stricmp(spd.SemanticName, "BLENDINDICES") == 0 && spd.SemanticIndex == 0) return 32; // j01 (u32) + j23 (u32)
            if (_stricmp(spd.SemanticName, "BLENDWEIGHT") == 0 && spd.SemanticIndex == 0) return 48;
            return D3D11_APPEND_ALIGNED_ELEMENT;
            };

        auto fmtFromMask = [](UINT mask, D3D_REGISTER_COMPONENT_TYPE ct)->DXGI_FORMAT {
            const bool c1 = (mask == 1), c2 = (mask <= 3), c3 = (mask <= 7), c4 = (mask <= 15);
            switch (ct) {
            case D3D_REGISTER_COMPONENT_UINT32:
                if (c1) return DXGI_FORMAT_R32_UINT;
                if (c2) return DXGI_FORMAT_R32G32_UINT;
                if (c3) return DXGI_FORMAT_R32G32B32_UINT;
                if (c4) return DXGI_FORMAT_R32G32B32A32_UINT;
                break;
            case D3D_REGISTER_COMPONENT_SINT32:
                if (c1) return DXGI_FORMAT_R32_SINT;
                if (c2) return DXGI_FORMAT_R32G32_SINT;
                if (c3) return DXGI_FORMAT_R32G32B32_SINT;
                if (c4) return DXGI_FORMAT_R32G32B32A32_SINT;
                break;
            case D3D_REGISTER_COMPONENT_FLOAT32:
                if (c1) return DXGI_FORMAT_R32_FLOAT;
                if (c2) return DXGI_FORMAT_R32G32_FLOAT;
                if (c3) return DXGI_FORMAT_R32G32B32_FLOAT;
                if (c4) return DXGI_FORMAT_R32G32B32A32_FLOAT;
                break;
            }
            return DXGI_FORMAT_UNKNOWN;
            };

        for (UINT i = 0; i < sd.InputParameters; ++i) {
            D3D11_SIGNATURE_PARAMETER_DESC spd{}; refl->GetInputParameterDesc(i, &spd);

            D3D11_INPUT_ELEMENT_DESC e{};
            e.SemanticName = spd.SemanticName;
            e.SemanticIndex = spd.SemanticIndex;
            e.InputSlot = 0;
            e.InputSlotClass = D3D11_INPUT_PER_VERTEX_DATA;
            e.InstanceDataStepRate = 0;

            // reflect-aware mapping:
            if (_stricmp(spd.SemanticName, "BLENDINDICES") == 0 && spd.SemanticIndex == 0) {
                // If VS declares uint2 (mask==3) -> R32G32_UINT; if uint4 (mask==15) -> R32G32B32A32_UINT
                if (spd.ComponentType == D3D_REGISTER_COMPONENT_UINT32 && spd.Mask <= 3)  e.Format = DXGI_FORMAT_R32G32_UINT;
                else if (spd.ComponentType == D3D_REGISTER_COMPONENT_UINT32 && spd.Mask == 15) e.Format = DXGI_FORMAT_R32G32B32A32_UINT;
                else                                                                           e.Format = fmtFromMask(spd.Mask, spd.ComponentType);
            }
            else if (_stricmp(spd.SemanticName, "BLENDWEIGHT") == 0 && spd.SemanticIndex == 0) {
                e.Format = DXGI_FORMAT_R32G32B32A32_FLOAT; // weights float4 @48
            }
            else {
                e.Format = fmtFromMask(spd.Mask, spd.ComponentType);
            }

            e.AlignedByteOffset = explicitOffset(spd);
            elems.push_back(e);
        }

        return dev->CreateInputLayout(elems.data(), (UINT)elems.size(), vsBlob, vsSize, outIL);
    }

    RR_API Result CreatePipeline(Device* dev, const PipelineDesc& pd, Pipeline** out) {
        ID3D11Device* d = d3d11::GetDevice(dev);

        auto* p = new Pipeline11();
        auto* VS = static_cast<Shader11*>(pd.vs);
        auto* PS = static_cast<Shader11*>(pd.ps);
        if (!VS || VS->bc.empty()) { delete p; return Result::Invalid; }
        p->vs = VS->vs; p->ps = PS ? PS->ps : nullptr;
        p->topo = mapTopo(pd.topology);

        HRESULT hr = S_OK;
        if (pd.input && pd.input->elements && pd.input->count) {
            // ---- explicit IL path (use the bench-provided layout) ----
            std::vector<D3D11_INPUT_ELEMENT_DESC> elems; elems.reserve(pd.input->count);
            for (uint32_t i = 0; i < pd.input->count; ++i) {
                const rr::InputElement& E = pd.input->elements[i];
                D3D11_INPUT_ELEMENT_DESC d3d{};
                d3d.SemanticName = E.semantic;
                d3d.SemanticIndex = E.semanticIndex;
                d3d.Format = MapFormat(E.format);
                d3d.InputSlot = E.slot;
                d3d.AlignedByteOffset = E.alignedByteOffset;
                d3d.InputSlotClass = E.perInstance ? D3D11_INPUT_PER_INSTANCE_DATA : D3D11_INPUT_PER_VERTEX_DATA;
                d3d.InstanceDataStepRate = E.perInstance ? E.stepRate : 0;
                elems.push_back(d3d);
            }
            hr = d->CreateInputLayout(elems.data(),
                (UINT)elems.size(),
                VS->bc.data(), VS->bc.size(),
                &p->il);
            if (FAILED(hr)) { delete p; return Result::Failed; }
        }
        else {
            // ---- fallback: reflect from VS ----
            if (FAILED(createILFromVS(d, VS->bc.data(), VS->bc.size(), &p->il))) {
                delete p; return Result::Failed;
            }
        }

        // depth
        D3D11_DEPTH_STENCIL_DESC dsd{};
        dsd.DepthEnable = pd.depthTest;
        dsd.DepthWriteMask = pd.depthWrite ? D3D11_DEPTH_WRITE_MASK_ALL : D3D11_DEPTH_WRITE_MASK_ZERO;
        dsd.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
        d->CreateDepthStencilState(&dsd, &p->dss);

        // rasterizer
        D3D11_RASTERIZER_DESC rs{};
        rs.FillMode = D3D11_FILL_SOLID; rs.CullMode = D3D11_CULL_BACK; rs.DepthClipEnable = TRUE;
        d->CreateRasterizerState(&rs, &p->rs);

        // blend
        D3D11_BLEND_DESC bd{};
        bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        d->CreateBlendState(&bd, &p->bs);

        *out = p; return Result::Ok;
    }


    // ==================================================
    // Texture / Sampler (simple 2D)
    // ==================================================
    class Texture2D11 final : public Texture2D {
    public:
        ComPtr<ID3D11Texture2D>          tex;
        ComPtr<ID3D11ShaderResourceView> srv;
        void Destroy() override { delete this; }
        Handle Native() const override { return (Handle)(uintptr_t)srv.Get(); }
    };

    class Sampler11 final : public Sampler {
    public:
        ComPtr<ID3D11SamplerState> s;
        void Destroy() override { delete this; }
    };

    RR_API Result CreateTexture2D(Device* dev, const Texture2DDesc& td, Texture2D** out) {
        ID3D11Device* d = d3d11::GetDevice(dev);

        DXGI_FORMAT fmt = DXGI_FORMAT_R8G8B8A8_UNORM;
        if (td.format == Format::BGRA8_UNORM) fmt = DXGI_FORMAT_B8G8R8A8_UNORM;
        else if (td.format == Format::RGBA8_UNORM) fmt = DXGI_FORMAT_R8G8B8A8_UNORM;
        else if (td.format == Format::D24S8)       fmt = DXGI_FORMAT_D24_UNORM_S8_UINT;

        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = td.w; desc.Height = td.h;
        desc.MipLevels = td.mips; desc.ArraySize = 1;
        desc.Format = fmt;
        desc.SampleDesc.Count = 1;
        desc.Usage = (td.usage == Usage::Dynamic) ? D3D11_USAGE_DYNAMIC : D3D11_USAGE_DEFAULT;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE
            | (td.renderTarget ? D3D11_BIND_RENDER_TARGET : 0)
            | (td.depth ? D3D11_BIND_DEPTH_STENCIL : 0);
        desc.CPUAccessFlags = (td.usage == Usage::Dynamic) ? D3D11_CPU_ACCESS_WRITE : 0;

        D3D11_SUBRESOURCE_DATA init{}, * pInit = nullptr;
        if (td.initialData) { init.pSysMem = td.initialData; init.SysMemPitch = (UINT)td.initialPitch; pInit = &init; }

        ComPtr<ID3D11Texture2D> tex;
        if (FAILED(d->CreateTexture2D(&desc, pInit, &tex))) return Result::Failed;

        D3D11_SHADER_RESOURCE_VIEW_DESC sv{}; sv.Format = desc.Format;
        sv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        sv.Texture2D.MipLevels = td.mips;

        ComPtr<ID3D11ShaderResourceView> srv;
        if (FAILED(d->CreateShaderResourceView(tex.Get(), &sv, &srv))) return Result::Failed;

        auto* t = new Texture2D11(); t->tex = tex; t->srv = srv; *out = t; return Result::Ok;
    }

    // ==================================================
    // CommandList (immediate context)
    // ==================================================
    class CommandList11 final : public CommandList {
    public:
        Device* devRef = nullptr;
        ID3D11DeviceContext* ctx = nullptr;
        Pipeline11* cur = nullptr;

        void Destroy() override { delete this; }
        void Begin() override {}
        void End()   override {}

        void SetPipeline(Pipeline* p_) override {
            cur = static_cast<Pipeline11*>(p_);
            ctx->IASetInputLayout(cur->il.Get());
            ctx->IASetPrimitiveTopology(cur->topo);
            ctx->RSSetState(cur->rs.Get());
            ctx->OMSetDepthStencilState(cur->dss.Get(), 0);
            float bf[4]{ 0,0,0,0 }; ctx->OMSetBlendState(cur->bs.Get(), bf, 0xFFFFFFFF);
            ctx->VSSetShader(cur->vs.Get(), nullptr, 0);
            ctx->PSSetShader(cur->ps.Get(), nullptr, 0);
        }

        void SetViewport(const Viewport& v) override {
            D3D11_VIEWPORT vp{ v.x, v.y, v.w, v.h, v.minD, v.maxD };
            ctx->RSSetViewports(1, &vp);
        }

        void BindVertexBuffer(Buffer* b, uint32_t slot, uint32_t offset) override {
            auto* bb = static_cast<Buffer11*>(b);
            UINT stride = bb->stride, offs = offset;
            ID3D11Buffer* buf = bb->buf.Get();
            ctx->IASetVertexBuffers(slot, 1, &buf, &stride, &offs);
        }
        void BindIndexBuffer(Buffer* b, Format indexFmt) override {
            auto* bb = static_cast<Buffer11*>(b);
            ctx->IASetIndexBuffer(bb->buf.Get(), mapIndexFmt(indexFmt), 0);
        }

        void VS_Const(uint32_t slot, Buffer* b) override {
            auto* bb = static_cast<Buffer11*>(b);
            ID3D11Buffer* cb = bb->buf.Get();
            ctx->VSSetConstantBuffers(slot, 1, &cb);
        }
        void PS_Const(uint32_t slot, Buffer* b) override {
            auto* bb = static_cast<Buffer11*>(b);
            ID3D11Buffer* cb = bb->buf.Get();
            ctx->PSSetConstantBuffers(slot, 1, &cb);
        }

        void VS_SRV(uint32_t slot, Buffer* structuredOrTexSRV) override {
            auto* bb = static_cast<Buffer11*>(structuredOrTexSRV);
            ID3D11ShaderResourceView* s = bb ? bb->srv.Get() : nullptr;
            ctx->VSSetShaderResources(slot, 1, &s);
        }
        void PS_SRV(uint32_t slot, Texture2D* tex) override {
            auto* t = static_cast<Texture2D11*>(tex);
            ID3D11ShaderResourceView* s = t ? t->srv.Get() : nullptr;
            ctx->PSSetShaderResources(slot, 1, &s);
        }
        void PS_Sampler(uint32_t slot, Sampler* smp) override {
            auto* s = static_cast<Sampler11*>(smp);
            ID3D11SamplerState* st = s ? s->s.Get() : nullptr;
            ctx->PSSetSamplers(slot, 1, &st);
        }

        void DrawIndexed(uint32_t indexCount, uint32_t startIndex, int32_t baseVertex) override {
            ctx->DrawIndexed(indexCount, startIndex, baseVertex);
        }
    };

    // Public helper so non-backend code can get a basic sampler without leaking internals
    RR_API Result CreateLinearWrapSampler(Device* dev, Sampler** out) {
        if (!dev || !out) return Result::Invalid;
        auto* d3d = d3d11::GetDevice(dev);
        D3D11_SAMPLER_DESC sd{};
        sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
        sd.MinLOD = 0.0f;
        sd.MaxLOD = D3D11_FLOAT32_MAX;

        Microsoft::WRL::ComPtr<ID3D11SamplerState> ss;
        if (FAILED(d3d->CreateSamplerState(&sd, &ss))) return Result::Failed;

        auto* s = new Sampler11();
        s->s = ss;
        *out = s;
        return Result::Ok;
    }

    RR_API Result CreateCommandList(Device* dev, CommandList** out) {
        auto* cl = new CommandList11();
        cl->devRef = dev;
        cl->ctx = d3d11::GetContext(dev);
        *out = cl; return Result::Ok;
    }

    // ==================================================
    // FrameGraph & Profiler (non-blocking stubs)
    // ==================================================
    class FrameGraph11 final : public FrameGraph {
    public:
        using Pass = std::pair<ExecuteFn, void*>;
        std::vector<Pass> passes;

        void Destroy() override { delete this; }

        PassHandle AddPass(const char*, ExecuteFn fn, void* user) override {
            passes.emplace_back(fn, user);
            return { (uint32_t)passes.size() - 1u };
        }
        void Compile() override {}
        void Execute() override {}
    };

    RR_API Result CreateFrameGraph(Device*, FrameGraph** out) { *out = new FrameGraph11(); return Result::Ok; }

    class Profiler11 final : public Profiler {
    public:
        void Destroy() override { delete this; }
        void BeginFrame(CommandList*) override {}
        void EndFrame(CommandList*) override {}
        bool Readback(GPUTimestamps&) override { return false; }
    };

    RR_API Result CreateProfiler(Device*, Profiler** out) { *out = new Profiler11(); return Result::Ok; }

} // namespace rr
