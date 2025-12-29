// rr_dx11.hpp — minimal DX11 skinning renderer (bench-parity)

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

#include "include/RiftAnimations/RiftAnimations.hpp"      // RF::RigPackage / RF::Player
#include "include/RiftRenderer/rr_types.hpp"         // rr::GLTFScene / rr::Pose
#include "include/RiftRenderer/rr_gltf.hpp"          // rr::LoadGLB

namespace rr {
    // ------------------- DX11 Handles -------------------
    struct DxHandles {
        ID3D11Device* dev = nullptr;
        ID3D11DeviceContext* ctx = nullptr;
        IDXGISwapChain* swap = nullptr;
        ID3D11RenderTargetView* rtv = nullptr;
        ID3D11DepthStencilView* dsv = nullptr;
    };

    // ------------------- Materials -------------------
    struct MaterialCPU {
        float baseColor[4]{ 1,1,1,1 };
        float emissive[4]{ 0,0,0,0 };     // rgb, a=intensity
        float absorption[4]{ 0,0,0,0 };   // 1/m
        float metallic = 0, roughness = 1, transmission = 0, thickness = 1, ior = 1.5f, sss = 0;
        float clearcoat = 0, clearcoatRough = 0, anisotropy = 0;
        uint32_t flags = 0;
        float rimPower = 2.0f, rimGain = 1.0f;
    };

    struct TexSet {
        ID3D11ShaderResourceView* base = nullptr; // albedo
        ID3D11ShaderResourceView* norm = nullptr; // normal
        ID3D11ShaderResourceView* rma = nullptr; // rough/metal/ao (or rough only)
    };

    struct InitDX11 {
        HWND hwnd = nullptr;
        int  width = 0;
        int  height = 0;
    };

    // ------------------- Renderer -------------------
    class RendererDX11 {
    public:
        RendererDX11();
        ~RendererDX11();

        // device / swapchain
        bool init(const InitDX11& init);
        void resize(int w, int h);
        void beginFrame(const float clear[4]);
        void endFrame();

        // bones palette (StructuredBuffer<float4x4> at t0)
        void setSkinnedPaletteCM(const float* m16, int count);

        // asset loading (bench-parity)
        bool loadGLB(const std::filesystem::path& path);
        bool loadOzzRig(
            const std::string& root,
            const std::vector<std::pair<std::string, std::string>>& nameToRelClip);

        bool loadMaterialsV1(
            const std::wstring& jsonPath,
            std::unordered_map<std::string, MaterialCPU>& out);

        TexSet loadSuperhumanTextures(const std::wstring& exeRoot);

        // camera + anim
        void setViewProjCM(const float* vp16_cm);
        void setViewProjCM(const std::array<float, 16>& vp_cm);
        void tickAnimation(float dt);

        // draw one skinned model at world matrix (column-major)
        void drawSkinnedAtWorld(
            const std::array<float, 16>& worldCM,
            const MaterialCPU& mat,
            const TexSet& tex,
            bool identityGm = false);

        // small accessors
        RF::RigPackage& rig() { return ozzPkg_; }
        RF::Player& player() { return ozzPlayer_; }
        bool getDxHandles(DxHandles& out) const;
        // CPU bench-style model built from GLB (see rr_dx11.cpp)
        struct CpuModel;
    private:


        // GPU draw part (one node/skin chunk)
        struct GpuPartDraw {
            uint32_t startIndex = 0;
            uint32_t indexCount = 0;
            int      skinSlot = -1;          // index into invBindSlots_
            std::array<float, 16> nodeWorld{   // GLB node world (column-major)
                1,0,0,0,
                0,1,0,0,
                0,0,1,0,
                0,0,0,1
            };
        };

        // DX11 basics
        ID3D11Device* dev_ = nullptr;
        ID3D11DeviceContext* ctx_ = nullptr;
        IDXGISwapChain* sc_ = nullptr;
        ID3D11RenderTargetView* rtv_ = nullptr;
        ID3D11Texture2D* ds_ = nullptr;
        ID3D11DepthStencilView* dsv_ = nullptr;
        ID3D11RasterizerState* rs_cullCW_ = nullptr;
        ID3D11RasterizerState* rs_flip_ = nullptr;
        ID3D11DepthStencilState* dss_default_ = nullptr;
        int                     W_ = 0, H_ = 0;

        // Shaders, layout, constant/structured buffers
        ID3D11VertexShader* vs_ = nullptr;
        ID3D11PixelShader* ps_ = nullptr;
        ID3D11InputLayout* il_ = nullptr;
        ID3D11Buffer* cbFrame_ = nullptr;   // b0  (u_viewProj,u_model,u_mat0,u_mat1,u_debug)
        ID3D11Buffer* bonesBuf_ = nullptr;  // t0  structured 64B
        ID3D11ShaderResourceView* bonesSRV_ = nullptr;
        ID3D11SamplerState* sampLinear_ = nullptr; // s0
        ID3D11SamplerState* sampAniso_ = nullptr; // s1

        // Old single-mesh path (VB_/IB_ used by new GPU parts too)
        ID3D11Buffer* VB_ = nullptr;
        ID3D11Buffer* IB_ = nullptr;
        UINT            indexCount_ = 0;

        // New bench-style path: CPU-built parts and per-skin inv-bind
        std::vector<GpuPartDraw>                           gpuParts_;   // draw list
        std::vector<std::vector<std::array<float, 16>>>    invBindSlots_; // [skinSlot][joint] (column-major)
        int                                                jointCount_ = 0;

        // Camera
        std::array<float, 16> VPcm_{
            1,0,0,0,
            0,1,0,0,
            0,0,1,0,
            0,0,0,1
        };

        // OZZ rig + animation
        RF::RigPackage          ozzPkg_;
        RF::Player              ozzPlayer_;
        int                     hipsIndex_ = -1;

        // Legacy GLTF→OZZ remap and invBind in OZZ order (not used by the new path,
        // but kept so other code that includes rr_dx11.hpp doesn't blow up).
        std::vector<int>                              gltfToOzz_;
        std::vector<std::array<float, 16>>            invBindGLB_OZZ_;
        rr::GLTFScene                                 gltfRig_;
        rr::Pose                                      gltfBind_;

        // Remember GLB path so loadOzzRig can build CpuModel from it
        std::filesystem::path glbPath_;

        // --- helpers cloned / adapted from bench ---
        static bool readFile(const std::wstring& path, std::vector<uint8_t>& out);
        //bool        createShadersFromCSO(const std::wstring& vs, const std::wstring& ps);
        static ID3D11ShaderResourceView* LoadSRV_WIC(ID3D11Device* dev, const std::wstring& file);

        // Old GLTFScene-based helpers (no longer used by rr_dx11.cpp, safe to leave declared)
        //std::array<float, 16> computeMeshWorld_NoReflect(
            //const rr::GLTFScene& rig,
            //const rr::Pose& bind,
            //bool identityGm,
            //bool* outReflected = nullptr) const;

        //bool buildGLBVertexBuffers(const rr::GLTFScene& rig);
     /*   bool buildRemapAndInvBind(
            const rr::GLTFScene& rig,
            const rr::Pose& bind,
            const std::vector<std::pair<std::string, std::string>>& nameToFile);*/

            // New bench-mirroring helpers (implemented in rr_dx11.cpp)
        bool buildCpuModelFromGLB(
            const std::filesystem::path& glbPath,
            const RF::Rig& rig,
            CpuModel& outModel);

        bool buildGLBVertexBuffersFromCpuModel(const CpuModel& model);

        // forbid copy
        RendererDX11(const RendererDX11&) = delete;
        RendererDX11& operator=(const RendererDX11&) = delete;
    };

} // namespace rr
