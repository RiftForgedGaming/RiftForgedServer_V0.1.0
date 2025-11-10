// rr_dx11.cpp — minimal DX11 skinning renderer (bench-parity)
#include "pch.h"
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#ifdef max
#undef max
#endif
#ifdef min
#undef min
#endif
#include <shellapi.h>
#include <objbase.h>
#include <wincodec.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <dxgi.h>
#include <nlohmann/json.hpp>
#pragma comment(lib, "Shell32.lib")
#pragma comment(lib, "Ole32.lib")
#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "User32.lib")
#pragma comment(lib, "Gdi32.lib")
#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "d3dcompiler.lib")
#pragma comment(lib, "dxgi.lib")


#include "../include/RiftRenderer/rr_dx11.hpp"
#include <sstream>
#include <wincodec.h>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <cmath>
#include <cassert>
#include <DirectXMath.h>

namespace dx = DirectX;

namespace rr {
    // rr_dx11.cpp (top or in an anonymous namespace)
    static std::string PathToUtf8(const std::filesystem::path& p) {
#if defined(_WIN32)
        // Use WinAPI for correct UTF-16 -> UTF-8 on Windows
        std::wstring ws = p.wstring();
        if (ws.empty()) return {};
        int n = ::WideCharToMultiByte(CP_UTF8, 0, ws.c_str(), (int)ws.size(), nullptr, 0, nullptr, nullptr);
        std::string out(n, '\0');
        if (n) ::WideCharToMultiByte(CP_UTF8, 0, ws.c_str(), (int)ws.size(), out.data(), n, nullptr, nullptr);
        return out;
#else
        // C++20 returns std::u8string; copy to std::string
        std::u8string u8 = p.u8string();
        return std::string(u8.begin(), u8.end());
#endif
    }

    // ===== tiny utils =====
    static inline void SafeRelease(IUnknown* p) { if (p) p->Release(); }

    // column-major mul: out = A * B (float[16])
    static inline void mul_col(float out[16], const float A[16], const float B[16]) {
        for (int c = 0; c < 4; ++c)
            for (int r = 0; r < 4; ++r)
                out[c * 4 + r] = A[0 * 4 + r] * B[c * 4 + 0] + A[1 * 4 + r] * B[c * 4 + 1] + A[2 * 4 + r] * B[c * 4 + 2] + A[3 * 4 + r] * B[c * 4 + 3];
    }
    template<typename T>
    static inline void SafeRelease(T*& p) { if (p) { p->Release(); p = nullptr; } }

    // ===== lifetime =====
    RendererDX11::~RendererDX11() {
        SafeRelease(bonesSRV_);
        SafeRelease(bonesBuf_);
        SafeRelease(cbFrame_);
        SafeRelease(il_);    SafeRelease(vs_);    SafeRelease(ps_);
        SafeRelease(sampLinear_); SafeRelease(sampAniso_);
        SafeRelease(VB_);    SafeRelease(IB_);
        SafeRelease(rs_cullCW_);  SafeRelease(rs_flip_);
        SafeRelease(dsv_);   SafeRelease(ds_);    SafeRelease(rtv_);
        SafeRelease(sc_);    SafeRelease(ctx_);   SafeRelease(dev_);

    }

    // ===== file load =====
    bool RendererDX11::readFile(const std::wstring& path, std::vector<uint8_t>& out) {
        FILE* f = nullptr; _wfopen_s(&f, path.c_str(), L"rb"); if (!f) return false;
        fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
        if (n <= 0) { fclose(f); return false; }
        out.resize((size_t)n);
        fread(out.data(), 1, (size_t)n, f); fclose(f); return true;
    }

    // ===== DX init =====
    bool RendererDX11::init(const InitDX11& init) {
        W_ = init.width; H_ = init.height;

        DXGI_SWAP_CHAIN_DESC sd{}; sd.BufferCount = 2;
        sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        sd.BufferDesc = { (UINT)W_, (UINT)H_, {0,1}, DXGI_FORMAT_R8G8B8A8_UNORM };
        sd.SampleDesc = { 1,0 }; sd.OutputWindow = init.hwnd;
        sd.Windowed = TRUE; sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;

        D3D_FEATURE_LEVEL fl{};
        if (FAILED(D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0,
            nullptr, 0, D3D11_SDK_VERSION, &sd, &sc_, &dev_, &fl, &ctx_))) return false;

        if (!sc_) return false;
        resize(W_, H_);

        // rasterizers
        {
            D3D11_RASTERIZER_DESC rd{};
            rd.FillMode = D3D11_FILL_SOLID; rd.CullMode = D3D11_CULL_BACK;
            rd.FrontCounterClockwise = FALSE; rd.DepthClipEnable = TRUE;
            dev_->CreateRasterizerState(&rd, &rs_cullCW_);
            rd.FrontCounterClockwise = TRUE; dev_->CreateRasterizerState(&rd, &rs_flip_);
        }

        // shaders (compiled CSO — SAME FILENAMES as bench)
        std::wstring exe = std::filesystem::current_path().wstring();
        std::wstring vsPath = exe + L"\\data\\shaders\\hlsl\\RRF_CompatVS.cso";
        std::wstring psPath = exe + L"\\data\\shaders\\hlsl\\RRF_CompatPS.cso";
        if (!createShadersFromCSO(vsPath, psPath)) return false;

        // constant buffer b0
        {
            D3D11_BUFFER_DESC cbd{};
            cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
            cbd.ByteWidth = 192;  // matches bench CBFrame size (48 floats)
            cbd.Usage = D3D11_USAGE_DYNAMIC; cbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
            dev_->CreateBuffer(&cbd, nullptr, &cbFrame_);
        }

        // bones buffer t0 structured(64B) — allocate for up to 64+root
        {
            D3D11_BUFFER_DESC bd{};
            bd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            bd.Usage = D3D11_USAGE_DYNAMIC; bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
            bd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
            bd.StructureByteStride = 64;
            bd.ByteWidth = 64 * 65; // 64 entries + root
            dev_->CreateBuffer(&bd, nullptr, &bonesBuf_);

            D3D11_SHADER_RESOURCE_VIEW_DESC sd{};
            sd.Format = DXGI_FORMAT_UNKNOWN; sd.ViewDimension = D3D11_SRV_DIMENSION_BUFFEREX;
            sd.BufferEx.FirstElement = 0; sd.BufferEx.NumElements = 65;
            dev_->CreateShaderResourceView(bonesBuf_, &sd, &bonesSRV_);
        }

        // samplers
        {
            D3D11_SAMPLER_DESC sl{}; sl.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
            sl.AddressU = sl.AddressV = sl.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
            sl.MaxLOD = D3D11_FLOAT32_MAX; dev_->CreateSamplerState(&sl, &sampLinear_);

            D3D11_SAMPLER_DESC sa{}; sa.Filter = D3D11_FILTER_ANISOTROPIC; sa.MaxAnisotropy = 8;
            sa.AddressU = sa.AddressV = sa.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
            sa.MaxLOD = D3D11_FLOAT32_MAX; dev_->CreateSamplerState(&sa, &sampAniso_);
        }

        return true;
    }

    void RendererDX11::resize(int w, int h) {
        if (!dev_ || !ctx_ || !sc_) return;
        W_ = w; H_ = h;
        SafeRelease(rtv_); SafeRelease(ds_); SafeRelease(dsv_);
        sc_->ResizeBuffers(0, (UINT)W_, (UINT)H_, DXGI_FORMAT_UNKNOWN, 0);

        ID3D11Texture2D* back = nullptr; sc_->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)&back);
        if (back) { dev_->CreateRenderTargetView(back, nullptr, &rtv_); back->Release(); }

        D3D11_TEXTURE2D_DESC td{};
        td.Width = (UINT)W_; td.Height = (UINT)H_;
        td.MipLevels = 1; td.ArraySize = 1; td.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
        td.SampleDesc.Count = 1; td.BindFlags = D3D11_BIND_DEPTH_STENCIL;
        dev_->CreateTexture2D(&td, nullptr, &ds_);
        dev_->CreateDepthStencilView(ds_, nullptr, &dsv_);
    }

    void RendererDX11::beginFrame(const float clear[4]) {
        ctx_->OMSetRenderTargets(1, &rtv_, dsv_);
        ctx_->ClearRenderTargetView(rtv_, clear);
        ctx_->ClearDepthStencilView(dsv_, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1.0f, 0);
        D3D11_VIEWPORT vp{ 0.f,0.f,(float)W_,(float)H_,0.f,1.f }; ctx_->RSSetViewports(1, &vp);
    }
    void RendererDX11::endFrame() { sc_->Present(1, 0); }

    // ===== shaders =====
    bool RendererDX11::createShadersFromCSO(const std::wstring& vsPath, const std::wstring& psPath) {
        std::vector<uint8_t> vsb, psb;
        if (!readFile(vsPath, vsb) || !readFile(psPath, psb)) return false;

        if (FAILED(dev_->CreateVertexShader(vsb.data(), vsb.size(), nullptr, &vs_))) return false;
        if (FAILED(dev_->CreatePixelShader(psb.data(), psb.size(), nullptr, &ps_))) return false;

        D3D11_INPUT_ELEMENT_DESC ild[] = {
          {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,     0,  0, D3D11_INPUT_PER_VERTEX_DATA,0},
          {"NORMAL",  0,DXGI_FORMAT_R32G32B32_FLOAT,     0, 12, D3D11_INPUT_PER_VERTEX_DATA,0},
          {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,        0, 24, D3D11_INPUT_PER_VERTEX_DATA,0},
          {"BLENDINDICES",0,DXGI_FORMAT_R32G32B32A32_UINT,0, 32, D3D11_INPUT_PER_VERTEX_DATA,0},
          {"BLENDWEIGHT", 0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,48, D3D11_INPUT_PER_VERTEX_DATA,0},
        };
        if (FAILED(dev_->CreateInputLayout(ild, _countof(ild), vsb.data(), vsb.size(), &il_))) return false;
        return true;
    }

    // ===== textures (WIC) =====
    ID3D11ShaderResourceView* RendererDX11::LoadSRV_WIC(ID3D11Device* dev, const std::wstring& file) {
        IWICImagingFactory* f = nullptr; IWICBitmapDecoder* dec = nullptr; IWICBitmapFrameDecode* fr = nullptr;
        IWICFormatConverter* cvt = nullptr; ID3D11ShaderResourceView* out = nullptr;

        auto cleanup = [&]() { if (cvt)cvt->Release(); if (fr)fr->Release(); if (dec)dec->Release(); if (f)f->Release(); };

        if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f)))) { cleanup(); return nullptr; }
        if (FAILED(f->CreateDecoderFromFilename(file.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnLoad, &dec))) { cleanup(); return nullptr; }
        if (FAILED(dec->GetFrame(0, &fr))) { cleanup(); return nullptr; }
        if (FAILED(f->CreateFormatConverter(&cvt))) { cleanup(); return nullptr; }
        if (FAILED(cvt->Initialize(fr, GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom))) { cleanup(); return nullptr; }

        UINT w = 0, h = 0; fr->GetSize(&w, &h); if (!w || !h) { cleanup(); return nullptr; }
        std::vector<uint8_t> rgba((size_t)w * h * 4); if (FAILED(cvt->CopyPixels(nullptr, w * 4, (UINT)rgba.size(), rgba.data()))) { cleanup(); return nullptr; }

        D3D11_TEXTURE2D_DESC td{}; td.Width = w; td.Height = h; td.MipLevels = 1; td.ArraySize = 1; td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        td.SampleDesc.Count = 1; td.BindFlags = D3D11_BIND_SHADER_RESOURCE; td.Usage = D3D11_USAGE_IMMUTABLE;
        D3D11_SUBRESOURCE_DATA srd{ rgba.data(), w * 4, 0 };
        ID3D11Texture2D* tex = nullptr; if (FAILED(dev->CreateTexture2D(&td, &srd, &tex))) { cleanup(); return nullptr; }
        dev->CreateShaderResourceView(tex, nullptr, &out); tex->Release(); cleanup(); return out;
    }

    // ===== public asset API =====
    bool RendererDX11::loadGLB(const std::filesystem::path& path)
    {
        if (!std::filesystem::exists(path)) return false;

        // use wide path because rr::LoadGLB takes wstring/wchar_t
        const std::wstring wpath = path.wstring();

        gltfRig_ = rr::GLTFScene{};
        std::string err;
        if (!rr::LoadGLB(wpath, gltfRig_, &err)) {   // <-- fix: pass wstring
            // optionally log 'err'
            return false;
        }

        gltfBind_ = rr::Pose{};
        rr::BuildBindPose(gltfRig_, gltfBind_);
        rr::ComputeGlobals(gltfRig_.skin, gltfBind_);
        return buildGLBVertexBuffers(gltfRig_);
    }

    bool rr::RendererDX11::getDxHandles(rr::DxHandles& out) const {
        out.dev = dev_;
        out.ctx = ctx_;
        out.swap = sc_;
        out.rtv = rtv_;
        out.dsv = dsv_;
        return out.dev && out.ctx;
    }



    bool RendererDX11::loadOzzRig(const std::string& root,
        const std::vector<std::pair<std::string, std::string>>& nameToRelClip)
    {
        if (!ozzPkg_.load(root, nameToRelClip)) return false;

        // pick Idle/TPose
        const char* prefer[] = { "Idle","A_TPose","TPose" };
        const ozz::animation::Animation* clip = nullptr;
        for (auto* n : prefer) { clip = ozzPkg_.bank.get(n); if (clip) break; }
        if (!clip) return false;
        if (!ozzPlayer_.bind(&ozzPkg_.rig, clip)) return false;
        ozzPlayer_.tick(0.0f);

        // hips index
        hipsIndex_ = 0; {
            auto names = ozzPkg_.rig.skeleton.joint_names();
            for (int i = 0; i < ozzPkg_.rig.numJoints(); ++i) {
                std::string n = names[i];
                std::transform(n.begin(), n.end(), n.begin(), [](unsigned char c) { return (char)std::tolower(c); });
                if (n == "hips" || n == "pelvis" || n == "def-hips") { hipsIndex_ = i; break; }
            }
        }

        // after GLB is loaded, build remap+invBind
        return buildRemapAndInvBind(gltfRig_, gltfBind_, nameToRelClip);
    }

    bool RendererDX11::loadMaterialsV1(const std::wstring& jsonPath,
        std::unordered_map<std::string, MaterialCPU>& out)
    {
        out.clear();

        // read the file
        std::vector<uint8_t> bytes;
        if (!readFile(jsonPath, bytes)) return false;
        std::string s(reinterpret_cast<const char*>(bytes.data()), bytes.size());

        nlohmann::json j = nlohmann::json::parse(s, nullptr, /*allow_exceptions=*/false);
        if (j.is_discarded() || !j.contains("materials")) return false;

        const nlohmann::json meta = j.contains("meta") ? j["meta"] : nlohmann::json::object();

        auto srgbToLinear = [](float c)->float {
            return (c <= 0.04045f) ? (c / 12.92f) : std::pow((c + 0.055f) / 1.055f, 2.4f);
            };

        auto hexSRGBtoLinearRGBA = [&](const std::string& hex, float out4[4], float alpha = 1.0f) {
            std::string h = hex;
            if (!h.empty() && h[0] == '#') h.erase(h.begin());
            unsigned v = 0;
            if (h.size() >= 6) { std::stringstream ss; ss << std::hex << h.substr(0, 6); ss >> v; }
            float r = ((v >> 16) & 0xFF) / 255.f;
            float g = ((v >> 8) & 0xFF) / 255.f;
            float b = ((v) & 0xFF) / 255.f;
            out4[0] = srgbToLinear(r);
            out4[1] = srgbToLinear(g);
            out4[2] = srgbToLinear(b);
            out4[3] = alpha;
            };

        auto flagsFromJson = [&](const nlohmann::json& jMeta, const nlohmann::json& arr)->uint32_t {
            uint32_t m = 0;
            if (!jMeta.contains("flag_bits") || !arr.is_array()) return 0;
            const auto& fb = jMeta["flag_bits"];
            for (const auto& s : arr) {
                if (!s.is_string()) continue;
                auto it = fb.find(s.get<std::string>());
                if (it != fb.end() && it->is_number_integer())
                    m |= (uint32_t)it->get<int>();
            }
            return m;
            };

        for (const auto& mj : j["materials"]) {
            if (!mj.contains("id") || !mj["id"].is_string()) continue;

            MaterialCPU M{};
            if (mj.contains("baseColor_srgb") && mj["baseColor_srgb"].is_string())
                hexSRGBtoLinearRGBA(mj["baseColor_srgb"].get<std::string>(), M.baseColor, 1.0f);
            else
                M.baseColor[0] = M.baseColor[1] = M.baseColor[2] = 1.0f, M.baseColor[3] = 1.0f;

            float emi[4]{ 1,1,1,0 };
            if (mj.contains("emissive_color") && mj["emissive_color"].is_string())
                hexSRGBtoLinearRGBA(mj["emissive_color"].get<std::string>(), emi, 1.0f);
            M.emissive[0] = emi[0];
            M.emissive[1] = emi[1];
            M.emissive[2] = emi[2];
            M.emissive[3] = mj.value("emissive_intensity", 0.0f);

            M.metallic = mj.value("metallic", 0.0f);
            M.roughness = mj.value("roughness", 1.0f);
            M.transmission = mj.value("transmission", 0.0f);
            M.thickness = mj.value("thickness_mm", 1.0f);
            M.ior = mj.value("ior", 1.5f);
            M.sss = mj.value("sss", 0.0f);
            M.clearcoat = mj.value("clearcoat", 0.0f);
            M.clearcoatRough = mj.value("clearcoatRough", 0.0f);
            M.anisotropy = mj.value("anisotropy", 0.0f);
            M.rimPower = mj.value("rim_power", 2.0f);
            M.rimGain = mj.value("rim_gain", 1.0f);

            if (mj.contains("absorption") && mj["absorption"].is_array() && mj["absorption"].size() >= 3) {
                M.absorption[0] = mj["absorption"][0].get<float>();
                M.absorption[1] = mj["absorption"][1].get<float>();
                M.absorption[2] = mj["absorption"][2].get<float>();
                M.absorption[3] = 0.0f;
            }
            else {
                M.absorption[0] = M.absorption[1] = M.absorption[2] = 0.0f; M.absorption[3] = 0.0f;
            }

            M.flags = flagsFromJson(meta, mj.value("flags", nlohmann::json::array()));

            out.emplace(mj["id"].get<std::string>(), M);
        }

        return true;
    }


    TexSet RendererDX11::loadSuperhumanTextures(const std::wstring& exeRoot) {
        TexSet ts{};
        auto P = [&](const wchar_t* rel)->std::wstring { return exeRoot + L"\\data\\textures\\superhuman_man\\" + rel; };
        ts.base = LoadSRV_WIC(dev_, P(L"T_Superhero_Male_Ligh.png"));            // or Dark.png
        ts.norm = LoadSRV_WIC(dev_, P(L"T_Superhero_Male_Normal.png"));
        ts.rma = LoadSRV_WIC(dev_, P(L"T_Superhero_Male_Roughness.png"));       // bind as rough-only (R channel)
        return ts;
    }

    // ===== camera + anim =====
    void RendererDX11::setViewProjCM(const dx::XMFLOAT4X4& VP_cm) {
        std::memcpy(VPcm_.data(), &VP_cm, sizeof(VPcm_));
    }
    void RendererDX11::tickAnimation(float dt) { ozzPlayer_.tick(dt); }

    // ===== compute mesh world (de-reflect) =====
    std::array<float, 16> RendererDX11::computeMeshWorld_NoReflect(
        const rr::GLTFScene& rig, const rr::Pose& bind, bool identityGm, bool* outReflected) const
    {
        if (outReflected) *outReflected = false;
        if (identityGm || rig.skin.joints.empty())
            return { 1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1 };

        int rootJoint = rig.skin.joints[0];
        int meshNode = (rootJoint >= 0 && (size_t)rootJoint < rig.skin.nodeParent.size()) ?
            rig.skin.nodeParent[(size_t)rootJoint] : -1;
        if (meshNode < 0 || (size_t)meshNode >= bind.global.size())
            return { 1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1 };

        std::array<float, 16> M = bind.global[(size_t)meshNode];

        // det of 3x3 (column-major)
        float m00 = M[0], m01 = M[4], m02 = M[8];
        float m10 = M[1], m11 = M[5], m12 = M[9];
        float m20 = M[2], m21 = M[6], m22 = M[10];
        float det = m00 * (m11 * m22 - m12 * m21) - m01 * (m10 * m22 - m12 * m20) + m02 * (m10 * m21 - m11 * m20);
        if (det < 0.0f) { M[0] *= -1.f; M[1] *= -1.f; M[2] *= -1.f; if (outReflected) *outReflected = true; }
        return M;
    }

    // ===== draw =====
    void RendererDX11::drawSkinnedAtWorld(const std::array<float, 16>& worldCM,
        const MaterialCPU& mat,
        const TexSet& tex,
        bool identityGm)
    {
        // Build bone palette: S[j] = BaseWorld * OZZ_World[j] * InvBind[j]
        const int ozzJ = ozzPkg_.rig.numJoints();
        const ozz::math::Float4x4* ozzM = ozzPlayer_.palette();
        const int palN = ozzPlayer_.paletteSize();
        if (ozzJ <= 0 || !VB_ || !IB_ || !ozzM || palN < ozzJ) return;

        bool reflected = false;
        auto baseWorld = computeMeshWorld_NoReflect(gltfRig_, gltfBind_, identityGm, &reflected);

        std::vector<std::array<float, 16>> bones((size_t)ozzJ + 1);
        for (int j = 0; j < ozzJ; ++j) {
            float Wj[16]; std::memcpy(Wj, &ozzM[j], 64);
            float B[16];  mul_col(B, Wj, invBindGLB_OZZ_[(size_t)j].data());
            mul_col(bones[(size_t)j].data(), baseWorld.data(), B);
        }
        bones[(size_t)ozzJ] = baseWorld; // root slot for unmapped

        // upload bones
        {
            D3D11_MAPPED_SUBRESOURCE map{};
            ctx_->Map(bonesBuf_, 0, D3D11_MAP_WRITE_DISCARD, 0, &map);
            std::memcpy(map.pData, bones.data(), bones.size() * sizeof(bones[0]));
            ctx_->Unmap(bonesBuf_, 0);
        }

        // CBFrame pack (matches bench unified VS/PS)
        struct CBFrame { float VP[16]; float M[16]; float mat0[4]; float mat1[4]; float dbg[4]; } cb{};
        std::memcpy(cb.VP, VPcm_.data(), 64);
        std::memcpy(cb.M, worldCM.data(), 64);
        cb.mat0[0] = mat.baseColor[0]; cb.mat0[1] = mat.baseColor[1]; cb.mat0[2] = mat.baseColor[2]; cb.mat0[3] = 1;
        cb.mat1[0] = (tex.base ? 1.f : 0.f); cb.mat1[1] = 0.f; cb.mat1[2] = 0.f; cb.mat1[3] = 0.f;
        cb.dbg[0] = 2; cb.dbg[1] = 0; cb.dbg[2] = 0; cb.dbg[3] = 0; // 2 = skinned mode
        {
            D3D11_MAPPED_SUBRESOURCE m{};
            ctx_->Map(cbFrame_, 0, D3D11_MAP_WRITE_DISCARD, 0, &m);
            std::memcpy(m.pData, &cb, sizeof(cb));
            ctx_->Unmap(cbFrame_, 0);
        }

        // bind pipeline
        UINT stride = 64, offs = 0;
        ctx_->IASetVertexBuffers(0, 1, &VB_, &stride, &offs);
        ctx_->IASetIndexBuffer(IB_, DXGI_FORMAT_R32_UINT, 0);
        ctx_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx_->IASetInputLayout(il_);
        ctx_->VSSetShader(vs_, nullptr, 0);
        ctx_->PSSetShader(ps_, nullptr, 0);
        ctx_->VSSetConstantBuffers(0, 1, &cbFrame_);
        ctx_->VSSetShaderResources(0, 1, &bonesSRV_);

        // textures: IMPORTANT — your CompatPS used t0 *or* t1.
        // In the bench CompatPS, we used t0 — bind albedo to slot 0 here:
        ID3D11ShaderResourceView* albedo = tex.base;
        ctx_->PSSetShaderResources(0, 1, &albedo);
        // optional extra slots (ignored by CompatPS)
        ID3D11ShaderResourceView* t1 = tex.norm, * t2 = tex.rma;
        ctx_->PSSetShaderResources(1, 1, &t1);
        ctx_->PSSetShaderResources(2, 1, &t2);

        ID3D11SamplerState* sams[2] = { sampLinear_, sampAniso_ };
        ctx_->PSSetSamplers(0, 2, sams);

        // culling — mirror-aware like bench
        ctx_->RSSetState(reflected ? rs_flip_ : rs_cullCW_);

        ctx_->DrawIndexed(indexCount_, 0, 0);
    }

    // ===== GLB → VB/IB =====
    bool RendererDX11::buildGLBVertexBuffers(const rr::GLTFScene& rig) {
        // 64-byte interleaved layout (bench)
        struct VSkinned {
            float px, py, pz;    //  0
            float nx, ny, nz;    // 12
            float u, v;         // 24
            uint32_t j0, j1, j2, j3; // 32
            float w0, w1, w2, w3; // 48
        }; static_assert(sizeof(VSkinned) == 64, "VSkinned must be 64B");

        const uint8_t* srcVB = rig.mesh.vertices.data();
        const uint32_t stride = rig.mesh.stride;
        if (stride < 64) return false;
        const size_t vcount = rig.mesh.vertices.size() / stride;
        const uint32_t indexCount = (uint32_t)rig.mesh.indices.size();
        std::vector<VSkinned> vb(vcount);

        size_t zeroW = 0;
        for (size_t i = 0; i < vcount; ++i) {
            const uint8_t* s = srcVB + i * stride;
            VSkinned v{};
            std::memcpy(&v.px, s + 0, 12);
            std::memcpy(&v.nx, s + 12, 12);
            std::memcpy(&v.u, s + 24, 8);

            const uint32_t* j = reinterpret_cast<const uint32_t*>(s + 32);
            const float* w = reinterpret_cast<const float*>(s + 48);
            float w0 = w[0], w1 = w[1], w2 = w[2], w3 = w[3];
            float sum = w0 + w1 + w2 + w3;
            if (sum > 1e-8f) { float inv = 1.f / sum; w0 *= inv; w1 *= inv; w2 *= inv; w3 *= inv; }
            else { w0 = 1; w1 = w2 = w3 = 0; ++zeroW; }
            v.j0 = j[0]; v.j1 = j[1]; v.j2 = j[2]; v.j3 = j[3];
            v.w0 = w0; v.w1 = w1; v.w2 = w2; v.w3 = w3;
            vb[i] = v;
        }

        const uint32_t* idx32 = reinterpret_cast<const uint32_t*>(rig.mesh.indices.data());
        std::vector<uint32_t> ib(indexCount); std::memcpy(ib.data(), idx32, indexCount * 4);

        // create buffers
        {
            D3D11_BUFFER_DESC bd{}; bd.BindFlags = D3D11_BIND_VERTEX_BUFFER; bd.ByteWidth = (UINT)(vb.size() * sizeof(VSkinned));
            D3D11_SUBRESOURCE_DATA sd{ vb.data(), 0, 0 };
            dev_->CreateBuffer(&bd, &sd, &VB_);
        }
        {
            D3D11_BUFFER_DESC bd{}; bd.BindFlags = D3D11_BIND_INDEX_BUFFER; bd.ByteWidth = (UINT)(ib.size() * sizeof(uint32_t));
            D3D11_SUBRESOURCE_DATA sd{ ib.data(), 0, 0 };
            dev_->CreateBuffer(&bd, &sd, &IB_);
        }

        indexCount_ = indexCount;
        return VB_ && IB_;
    }

    // ===== Remap & InvBind =====
    bool RendererDX11::buildRemapAndInvBind(
        const rr::GLTFScene& rig, const rr::Pose& bind,
        const std::vector<std::pair<std::string, std::string>>& nameToFile)
    {
        // build a simple best-pose remap (bench heuristic). If you already load remap.json, you can replace this with that path.
        const int glbJ = (int)rig.skin.joints.size();
        const int ozzJ = ozzPkg_.rig.numJoints();
        if (glbJ <= 0 || ozzJ <= 0) return false;

        gltfToOzz_.assign(glbJ, -1);

        // TPose/Idle reference palette from OZZ
        std::vector<ozz::math::Float4x4> ozzRef;
        {
            int tpose = -1;
            const char* prefer[] = { "A_TPose","TPose","Idle","Idle_Loop" };
            for (int p = 0; p < 4; ++p) {
                for (size_t i = 0; i < nameToFile.size(); ++i)
                    if (_stricmp(nameToFile[i].first.c_str(), prefer[p]) == 0) { tpose = (int)i; break; }
                if (tpose >= 0) break;
            }
            RF::Player bak = ozzPlayer_;
            if (tpose >= 0) {
                if (const auto* ref = ozzPkg_.bank.get(nameToFile[(size_t)tpose].first.c_str())) {
                    ozzPlayer_.bind(&ozzPkg_.rig, ref);
                    ozzPlayer_.tick(0.0f);
                }
            }
            const ozz::math::Float4x4* P = ozzPlayer_.palette();
            int N = ozzPlayer_.paletteSize();
            if (P && N > 0) ozzRef.assign(P, P + N);
            ozzPlayer_ = bak;
        }

        // brute-map by minimal squared error of global mats at bind pose
        for (int gj = 0; gj < glbJ; ++gj) {
            int node = rig.skin.joints[(size_t)gj];
            if (node < 0 || (size_t)node >= bind.global.size()) continue;
            const float* Gm = bind.global[(size_t)node].data();

            float best = 1e30f; int bestK = -1;
            for (int k = 0; k < (int)ozzRef.size(); ++k) {
                alignas(16) float b[16]; std::memcpy(b, &ozzRef[(size_t)k], 64);
                float d = 0.f;
                for (int r = 0; r < 3; ++r) { int base = r * 4; for (int c = 0; c < 4; ++c) { float e = Gm[base + c] - b[base + c]; d += e * e; } }
                if (d < best) { best = d; bestK = k; }
            }
            if (bestK >= 0 && best < 1e-1f) gltfToOzz_[(size_t)gj] = bestK;
            else gltfToOzz_[(size_t)gj] = (gj < ozzJ ? gj : ozzJ - 1);
        }

        // choose invBind per OZZ joint from GLTF invBind that is used most by vertices (simple bestCount like bench)
        std::vector<uint32_t> used((size_t)glbJ, 0);
        const uint8_t* srcVB = rig.mesh.vertices.data();
        const uint32_t stride = rig.mesh.stride;
        const size_t vcount = rig.mesh.vertices.size() / stride;
        for (size_t i = 0; i < vcount; ++i) {
            const uint8_t* s = srcVB + i * stride;
            const uint32_t* j = reinterpret_cast<const uint32_t*>(s + 32);
            const float* w = reinterpret_cast<const float*>(s + 48);
            if (w[0] > 0 && j[0] < (uint32_t)glbJ) ++used[j[0]];
            if (w[1] > 0 && j[1] < (uint32_t)glbJ) ++used[j[1]];
            if (w[2] > 0 && j[2] < (uint32_t)glbJ) ++used[j[2]];
            if (w[3] > 0 && j[3] < (uint32_t)glbJ) ++used[j[3]];
        }

        invBindGLB_OZZ_.assign((size_t)ozzJ, { 1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1 });
        std::vector<uint32_t> bestCount((size_t)ozzJ, 0);
        for (int gj = 0; gj < glbJ; ++gj) {
            int oi = gltfToOzz_[(size_t)gj]; if (oi < 0 || oi >= ozzJ) continue;
            const uint32_t cnt = used[(size_t)gj];
            if (cnt >= bestCount[(size_t)oi]) {
                invBindGLB_OZZ_[(size_t)oi] = rig.skin.invBind[(size_t)gj];
                bestCount[(size_t)oi] = cnt;
            }
        }

        return true;
    }

} // namespace rr
