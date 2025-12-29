// rr_dx11_world.cpp — terrain + skybox DX11 world rendering implementation
// Aligned to rr_dx11.cpp conventions: Column-Major, LH, **CW-front** (FrontCounterClockwise = FALSE)

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <d3d11.h>
#include <dxgi.h>
#include <d3dcompiler.h>

#include <vector>
#include <array>
#include <cstdint>
#include <cstring>

#include "include/RiftRenderer/rr_world.hpp"

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "d3dcompiler.lib")

namespace {

    template<class T>
    static void SafeRelease(T*& p) { if (p) { p->Release(); p = nullptr; } }

    // Column-major 4x4 multiply: C = A * B (matches rr_dx11.cpp mul_col)
    static std::array<float, 16> MulCM(const std::array<float, 16>& A, const std::array<float, 16>& B) {
        std::array<float, 16> C{};
        for (int col = 0; col < 4; ++col) {
            for (int row = 0; row < 4; ++row) {
                float s = 0.0f;
                for (int k = 0; k < 4; ++k) {
                    s += A[k * 4 + row] * B[col * 4 + k];
                }
                C[col * 4 + row] = s;
            }
        }
        return C;
    }

    static std::array<float, 16> TranslationCM(float x, float y, float z) {
        // Column-major translation at indices 12,13,14 (matches rr_dx11.cpp)
        std::array<float, 16> M{
            1,0,0,0,
            0,1,0,0,
            0,0,1,0,
            x,y,z,1
        };
        return M;
    }

    struct CB_MVP {
        float mvp[16];
    };

    static ID3DBlob* CompileHlsl(const char* src, const char* entry, const char* target) {
        UINT flags = D3DCOMPILE_ENABLE_STRICTNESS;
#if defined(_DEBUG)
        flags |= D3DCOMPILE_DEBUG | D3DCOMPILE_SKIP_OPTIMIZATION;
#else
        flags |= D3DCOMPILE_OPTIMIZATION_LEVEL3;
#endif

        ID3DBlob* code = nullptr;
        ID3DBlob* errs = nullptr;

        HRESULT hr = D3DCompile(
            src, std::strlen(src),
            nullptr, nullptr, nullptr,
            entry, target, flags, 0,
            &code, &errs);

        if (FAILED(hr)) {
            if (errs) {
                OutputDebugStringA((const char*)errs->GetBufferPointer());
                errs->Release();
            }
            SafeRelease(code);
            return nullptr;
        }

        SafeRelease(errs);
        return code;
    }

    // --- Built-in shaders (TU-local) ---
    static constexpr const char* kTRN_Diffuse_VS = R"(
#pragma pack_matrix(column_major)
cbuffer VSConstants : register(b0) { float4x4 mvp; }
struct VSIn  { float3 p:POSITION; float3 n:NORMAL; };
struct VSOut { float4 sv:SV_POSITION; float3 n:NORMAL; };
VSOut main(VSIn i){ VSOut o; o.sv = mul(mvp, float4(i.p,1)); o.n=i.n; return o; }
)";

    static constexpr const char* kTRN_Diffuse_PS = R"(
struct PSIn { float4 sv:SV_POSITION; float3 n:NORMAL; };
float4 main(PSIn i):SV_Target{
  float l = saturate(0.25 + 0.75 * dot(normalize(i.n), normalize(float3(0.4,1,0.2))));
  return float4(0.15,0.45,0.18,1) * l;
}
)";

    static constexpr const char* kSKY_VS = R"(
#pragma pack_matrix(column_major)
cbuffer VSConstants : register(b0) { float4x4 mvp; }
struct VSIn  { float3 p:POSITION; };
struct VSOut { float4 sv:SV_POSITION; float3 dir:TEXCOORD0; };
VSOut main(VSIn i){ VSOut o; o.sv=mul(mvp,float4(i.p,1)); o.dir=i.p; return o; }
)";

    static constexpr const char* kSKY_PS = R"(
struct PSIn { float4 sv:SV_POSITION; float3 dir:TEXCOORD0; };
float4 main(PSIn i):SV_Target{
  float y = saturate(i.dir.y * 0.5 + 0.5);
  float3 top=float3(0.06,0.08,0.12);
  float3 mid=float3(0.20,0.28,0.42);
  float3 col=lerp(top,mid,y);
  return float4(col,1);
}
)";

} // anon

namespace rr {

    struct WorldPassDX11::Impl {
        // shared constants
        ID3D11Buffer* cbMvp = nullptr;

        // terrain pipeline
        ID3D11VertexShader* vsTrn = nullptr;
        ID3D11PixelShader* psTrn = nullptr;
        ID3D11InputLayout* ilTrn = nullptr;

        // sky pipeline
        ID3D11VertexShader* vsSky = nullptr;
        ID3D11PixelShader* psSky = nullptr;
        ID3D11InputLayout* ilSky = nullptr;

        // Rasterizer (match rr_dx11.cpp: CW-front via FrontCounterClockwise = FALSE)
        ID3D11RasterizerState* rsTrn = nullptr; // BACK cull
        ID3D11RasterizerState* rsSky = nullptr; // NO cull

        // Depth
        ID3D11DepthStencilState* dssTrn = nullptr; // LESS, write ALL
        ID3D11DepthStencilState* dssSky = nullptr; // LESS_EQUAL, write ZERO

        // sky geometry (unit-ish cube around origin, translated to camera)
        ID3D11Buffer* skyVB = nullptr;
        ID3D11Buffer* skyIB = nullptr;
        std::uint32_t skyIndexCount = 0;
    };

    static DXGI_FORMAT ToDxgi(IndexFormat f) {
        return (f == IndexFormat::U16) ? DXGI_FORMAT_R16_UINT : DXGI_FORMAT_R32_UINT;
    }

    bool WorldPassDX11::init(ID3D11Device* dev, ID3D11DeviceContext* ctx) {
        shutdown();

        dev_ = dev;
        ctx_ = ctx;
        if (!dev_ || !ctx_) return false;

        impl_ = new Impl();

        // constant buffer b0 (mvp)
        {
            D3D11_BUFFER_DESC bd{};
            bd.ByteWidth = sizeof(CB_MVP);
            bd.Usage = D3D11_USAGE_DYNAMIC;
            bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
            bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;

            if (FAILED(dev_->CreateBuffer(&bd, nullptr, &impl_->cbMvp))) return false;
        }

        // compile + create shaders
        ID3DBlob* trnVS = CompileHlsl(kTRN_Diffuse_VS, "main", "vs_5_0");
        ID3DBlob* trnPS = CompileHlsl(kTRN_Diffuse_PS, "main", "ps_5_0");
        ID3DBlob* skyVS = CompileHlsl(kSKY_VS, "main", "vs_5_0");
        ID3DBlob* skyPS = CompileHlsl(kSKY_PS, "main", "ps_5_0");
        if (!trnVS || !trnPS || !skyVS || !skyPS) {
            SafeRelease(trnVS); SafeRelease(trnPS); SafeRelease(skyVS); SafeRelease(skyPS);
            return false;
        }

        if (FAILED(dev_->CreateVertexShader(trnVS->GetBufferPointer(), trnVS->GetBufferSize(), nullptr, &impl_->vsTrn))) return false;
        if (FAILED(dev_->CreatePixelShader(trnPS->GetBufferPointer(), trnPS->GetBufferSize(), nullptr, &impl_->psTrn))) return false;
        if (FAILED(dev_->CreateVertexShader(skyVS->GetBufferPointer(), skyVS->GetBufferSize(), nullptr, &impl_->vsSky))) return false;
        if (FAILED(dev_->CreatePixelShader(skyPS->GetBufferPointer(), skyPS->GetBufferSize(), nullptr, &impl_->psSky))) return false;

        // input layouts
        {
            D3D11_INPUT_ELEMENT_DESC trnIL[] = {
                { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0,  D3D11_INPUT_PER_VERTEX_DATA, 0 },
                { "NORMAL",   0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0 },
            };
            if (FAILED(dev_->CreateInputLayout(trnIL, 2, trnVS->GetBufferPointer(), trnVS->GetBufferSize(), &impl_->ilTrn))) return false;

            D3D11_INPUT_ELEMENT_DESC skyIL[] = {
                { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
            };
            if (FAILED(dev_->CreateInputLayout(skyIL, 1, skyVS->GetBufferPointer(), skyVS->GetBufferSize(), &impl_->ilSky))) return false;
        }

        SafeRelease(trnVS); SafeRelease(trnPS); SafeRelease(skyVS); SafeRelease(skyPS);

        // rasterizer states (EXPLICIT CW-front)
        {
            D3D11_RASTERIZER_DESC rd{};
            rd.FillMode = D3D11_FILL_SOLID;
            rd.CullMode = D3D11_CULL_BACK;
            rd.DepthClipEnable = TRUE;

            // Match rr_dx11.cpp: CW is front => FrontCounterClockwise = FALSE
            rd.FrontCounterClockwise = FALSE;

            if (FAILED(dev_->CreateRasterizerState(&rd, &impl_->rsTrn))) return false;

            rd.CullMode = D3D11_CULL_NONE; // skybox inside cube
            if (FAILED(dev_->CreateRasterizerState(&rd, &impl_->rsSky))) return false;
        }

        // depth states (create once; DO NOT recreate per-draw)
        {
            D3D11_DEPTH_STENCIL_DESC dd{};
            dd.DepthEnable = TRUE;
            dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
            dd.DepthFunc = D3D11_COMPARISON_LESS;
            if (FAILED(dev_->CreateDepthStencilState(&dd, &impl_->dssTrn))) return false;

            dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
            dd.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
            if (FAILED(dev_->CreateDepthStencilState(&dd, &impl_->dssSky))) return false;
        }

        // sky cube geometry (positions only)
        {
            struct V3 { float x, y, z; };
            constexpr float s = 1.0f;
            const V3 v[] = {
                {-s,-s,-s},{-s,+s,-s},{+s,+s,-s},{+s,-s,-s},
                {-s,-s,+s},{-s,+s,+s},{+s,+s,+s},{+s,-s,+s},
            };
            const std::uint16_t idx[] = {
                0,1,2, 0,2,3, // -Z
                4,6,5, 4,7,6, // +Z
                4,5,1, 4,1,0, // -X
                3,2,6, 3,6,7, // +X
                1,5,6, 1,6,2, // +Y
                4,0,3, 4,3,7, // -Y
            };
            impl_->skyIndexCount = (std::uint32_t)(sizeof(idx) / sizeof(idx[0]));

            D3D11_BUFFER_DESC vbd{};
            vbd.ByteWidth = (UINT)sizeof(v);
            vbd.Usage = D3D11_USAGE_IMMUTABLE;
            vbd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
            D3D11_SUBRESOURCE_DATA vsd{ (void*)v, 0, 0 };
            if (FAILED(dev_->CreateBuffer(&vbd, &vsd, &impl_->skyVB))) return false;

            D3D11_BUFFER_DESC ibd{};
            ibd.ByteWidth = (UINT)sizeof(idx);
            ibd.Usage = D3D11_USAGE_IMMUTABLE;
            ibd.BindFlags = D3D11_BIND_INDEX_BUFFER;
            D3D11_SUBRESOURCE_DATA isd{ (void*)idx, 0, 0 };
            if (FAILED(dev_->CreateBuffer(&ibd, &isd, &impl_->skyIB))) return false;
        }

        return true;
    }

    void WorldPassDX11::shutdown() {
        if (impl_) {
            SafeRelease(impl_->cbMvp);

            SafeRelease(impl_->vsTrn);
            SafeRelease(impl_->psTrn);
            SafeRelease(impl_->ilTrn);

            SafeRelease(impl_->vsSky);
            SafeRelease(impl_->psSky);
            SafeRelease(impl_->ilSky);

            SafeRelease(impl_->rsTrn);
            SafeRelease(impl_->rsSky);

            SafeRelease(impl_->dssTrn);
            SafeRelease(impl_->dssSky);

            SafeRelease(impl_->skyVB);
            SafeRelease(impl_->skyIB);

            delete impl_;
            impl_ = nullptr;
        }
        dev_ = nullptr;
        ctx_ = nullptr;
        W_ = H_ = 0;
    }

    void WorldPassDX11::resize(int w, int h) {
        W_ = w; H_ = h;
    }

    void WorldPassDX11::setViewProjCM(const std::array<float, 16>& vpCM) {
        VPcm_ = vpCM;
    }

    void WorldPassDX11::setCameraPos(const std::array<float, 3>& camPos) {
        camPos_ = camPos;
    }

    static void UploadMvp(ID3D11DeviceContext* ctx, ID3D11Buffer* cb, const std::array<float, 16>& mvpCM) {
        D3D11_MAPPED_SUBRESOURCE ms{};
        if (SUCCEEDED(ctx->Map(cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) {
            CB_MVP c{};
            std::memcpy(c.mvp, mvpCM.data(), sizeof(float) * 16);
            std::memcpy(ms.pData, &c, sizeof(CB_MVP));
            ctx->Unmap(cb, 0);
        }
    }

    void WorldPassDX11::drawSkybox() {
        if (!impl_ || !ctx_ || !impl_->skyVB || !impl_->skyIB) return;

        // Sky is centered on camera: world = T(camPos)
        const auto world = TranslationCM(camPos_[0], camPos_[1], camPos_[2]);
        const auto mvp = MulCM(VPcm_, world);

        // Pipeline
        ctx_->IASetInputLayout(impl_->ilSky);
        ctx_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

        UINT stride = sizeof(float) * 3;
        UINT offset = 0;
        ctx_->IASetVertexBuffers(0, 1, &impl_->skyVB, &stride, &offset);
        ctx_->IASetIndexBuffer(impl_->skyIB, DXGI_FORMAT_R16_UINT, 0);

        ctx_->VSSetShader(impl_->vsSky, nullptr, 0);
        ctx_->PSSetShader(impl_->psSky, nullptr, 0);

        ctx_->RSSetState(impl_->rsSky);
        ctx_->OMSetDepthStencilState(impl_->dssSky, 0);

        // Upload MVP (column-major)
        UploadMvp(ctx_, impl_->cbMvp, mvp);

        // Bind CB to VS (PS doesn't use it here)
        ctx_->VSSetConstantBuffers(0, 1, &impl_->cbMvp);

        ctx_->DrawIndexed(impl_->skyIndexCount, 0, 0);
    }

    void WorldPassDX11::drawTerrain(const TerrainDrawDX11& t) {
        if (!impl_ || !ctx_) return;
        if (!t.vb || !t.ib || t.indexCount == 0) return;

        // This implementation expects POSITION(float3) + NORMAL(float3) interleaved.
        // If your terrain VB doesn't match that, you MUST change ilTrn + shader accordingly.
        if (t.vertexStrideBytes < 24) return;

        const auto mvp = MulCM(VPcm_, t.worldCM);

        // Pipeline
        ctx_->IASetInputLayout(impl_->ilTrn);
        ctx_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

        const UINT stride = (UINT)t.vertexStrideBytes;
        const UINT offset = 0;
        ctx_->IASetVertexBuffers(0, 1, &t.vb, &stride, &offset);
        ctx_->IASetIndexBuffer(t.ib, ToDxgi(t.indexFormat), 0);

        ctx_->VSSetShader(impl_->vsTrn, nullptr, 0);
        ctx_->PSSetShader(impl_->psTrn, nullptr, 0);

        ctx_->RSSetState(impl_->rsTrn);
        ctx_->OMSetDepthStencilState(impl_->dssTrn, 0);

        // Upload MVP (column-major)
        UploadMvp(ctx_, impl_->cbMvp, mvp);

        ctx_->VSSetConstantBuffers(0, 1, &impl_->cbMvp);

        // DrawIndexed uses baseVertexLocation as the 3rd param
        ctx_->DrawIndexed(
            (UINT)t.indexCount,
            (UINT)t.startIndex,
            (INT)t.baseVertex
        );
    }

} // namespace rr
