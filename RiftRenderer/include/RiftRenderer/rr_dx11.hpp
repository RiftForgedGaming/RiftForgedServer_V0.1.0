#pragma once

#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>
#include <d3dcompiler.h>
#include <array>
#include <string>
#include <vector>
#include <unordered_map>
#include <filesystem>
#include <memory> // Required for unique_ptr

#include "include/RiftAnimations/RiftAnimations.hpp"
#include "include/RiftRenderer/rr_types.hpp"
#include "include/RiftRenderer/rr_gltf.hpp"

// [FIX] Forward declare the VFX system
namespace rr::vfx { class ParticleSystem; }

namespace rr {
    struct DxHandles {
        ID3D11Device* dev = nullptr;
        ID3D11DeviceContext* ctx = nullptr;
        IDXGISwapChain* swap = nullptr;
        ID3D11RenderTargetView* rtv = nullptr;
        ID3D11DepthStencilView* dsv = nullptr;
    };

    struct MaterialCPU {
        float baseColor[4]{ 1,1,1,1 };
        float emissive[4]{ 0,0,0,0 };
        float absorption[4]{ 0,0,0,0 };
        float metallic = 0, roughness = 1, transmission = 0, thickness = 1, ior = 1.5f, sss = 0;
        float clearcoat = 0, clearcoatRough = 0, anisotropy = 0;
        uint32_t flags = 0;
        float rimPower = 2.0f, rimGain = 1.0f;
    };

    struct TexSet {
        ID3D11ShaderResourceView* base = nullptr;
        ID3D11ShaderResourceView* norm = nullptr;
        ID3D11ShaderResourceView* rma = nullptr;
    };

    struct InitDX11 {
        HWND hwnd = nullptr;
        int  width = 0;
        int  height = 0;
    };

    class RendererDX11 {
    public:
        RendererDX11();
        ~RendererDX11();

        bool init(const InitDX11& init);
        void resize(int w, int h);
        void beginFrame(const float clear[4]);
        void endFrame();

        void setSkinnedPaletteCM(const float* m16, int count);

        bool loadGLB(const std::filesystem::path& path);
        bool loadOzzRig(const std::string& root, const std::vector<std::pair<std::string, std::string>>& nameToRelClip);
        bool loadMaterialsV1(const std::wstring& jsonPath, std::unordered_map<std::string, MaterialCPU>& out);
        TexSet loadSuperhumanTextures(const std::wstring& exeRoot);

        void setViewProjCM(const float* vp16_cm);
        void setViewProjCM(const std::array<float, 16>& vp_cm);
        void tickAnimation(float dt);
        void PrepareForSkinnedDraw();
        void drawSkinnedAtWorld(const std::array<float, 16>& worldCM, const MaterialCPU& mat, const TexSet& tex, bool identityGm = false);

        RF::RigPackage& rig() { return ozzPkg_; }
        RF::Player& player() { return ozzPlayer_; }
        bool getDxHandles(DxHandles& out) const;

        struct CpuModel;

        // [FIX] VFX Methods
        void initVFX();
        void updateVFX(float dt);
        void drawVFX(const float* viewCM, const float* projCM);
        rr::vfx::ParticleSystem& vfx();

    private:
        struct GpuPartDraw {
            uint32_t startIndex = 0;
            uint32_t indexCount = 0;
            int      skinSlot = -1;
            std::array<float, 16> nodeWorld{ 1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1 };
        };
        UINT bonesCapacity_ = 0;
        ID3D11Device* dev_ = nullptr;
        ID3D11DeviceContext* ctx_ = nullptr;
        IDXGISwapChain* sc_ = nullptr;
        ID3D11RenderTargetView* rtv_ = nullptr;
        ID3D11Texture2D* ds_ = nullptr;
        ID3D11DepthStencilView* dsv_ = nullptr;
        ID3D11RasterizerState* rs_cullCW_ = nullptr;
        ID3D11RasterizerState* rs_flip_ = nullptr;
        ID3D11DepthStencilState* dss_default_ = nullptr;
        int W_ = 0, H_ = 0;

        ID3D11VertexShader* vs_ = nullptr;
        ID3D11PixelShader* ps_ = nullptr;
        ID3D11InputLayout* il_ = nullptr;
        ID3D11Buffer* cbFrame_ = nullptr;
        ID3D11Buffer* bonesBuf_ = nullptr;
        ID3D11ShaderResourceView* bonesSRV_ = nullptr;
        ID3D11SamplerState* sampLinear_ = nullptr;
        ID3D11SamplerState* sampAniso_ = nullptr;

        ID3D11Buffer* VB_ = nullptr;
        ID3D11Buffer* IB_ = nullptr;
        UINT indexCount_ = 0;

        std::vector<GpuPartDraw> gpuParts_;
        std::vector<std::vector<std::array<float, 16>>> invBindSlots_;
        int jointCount_ = 0;

        std::array<float, 16> VPcm_{ 1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1 };

        RF::RigPackage ozzPkg_;
        RF::Player ozzPlayer_;
        int hipsIndex_ = -1;

        std::vector<int> gltfToOzz_;
        std::vector<std::array<float, 16>> invBindGLB_OZZ_;
        rr::GLTFScene gltfRig_;
        rr::Pose gltfBind_;
        std::filesystem::path glbPath_;

        static bool readFile(const std::wstring& path, std::vector<uint8_t>& out);
        static ID3D11ShaderResourceView* LoadSRV_WIC(ID3D11Device* dev, const std::wstring& file);

        bool buildCpuModelFromGLB(const std::filesystem::path& glbPath, const RF::Rig& rig, CpuModel& outModel);
        bool buildGLBVertexBuffersFromCpuModel(const CpuModel& model);

        // [FIX] VFX Member Variables
        std::unique_ptr<rr::vfx::ParticleSystem> vfxSys_;
        ID3D11Buffer* vfxVB_ = nullptr;
        ID3D11VertexShader* vfxVS_ = nullptr;
        ID3D11PixelShader* vfxPS_ = nullptr;
        ID3D11InputLayout* vfxIL_ = nullptr;
        ID3D11BlendState* vfxBlend_ = nullptr;
        ID3D11RasterizerState* vfxRS_ = nullptr;
        ID3D11Buffer* vfxCB_ = nullptr;

        RendererDX11(const RendererDX11&) = delete;
        RendererDX11& operator=(const RendererDX11&) = delete;
    };
}