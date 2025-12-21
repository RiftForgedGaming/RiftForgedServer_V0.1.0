#pragma once
// rr_dx11.hpp — minimal DX11 skinning renderer (bench-parity)
// Public header must NOT pull Windows/D3D headers. Keep it forward-declared.

#include <array>
#include <string>
#include <vector>
#include <unordered_map>
#include <filesystem>
#include <cstdint>

// Project headers
#include "include/RiftAnimations/RiftAnimations.hpp" // RF::RigPackage / RF::Player
#include "rr_types.hpp"                              // rr::GLTFScene / rr::Pose
#include "rr_gltf.hpp"                               // rr::LoadGLB

// ------------------- Forward decls (no windows.h / d3d11.h in header) -------------------
struct ID3D11Device;
struct ID3D11DeviceContext;
struct IDXGISwapChain;
struct ID3D11RenderTargetView;
struct ID3D11Texture2D;
struct ID3D11DepthStencilView;
struct ID3D11RasterizerState;
struct ID3D11VertexShader;
struct ID3D11PixelShader;
struct ID3D11InputLayout;
struct ID3D11Buffer;
struct ID3D11ShaderResourceView;
struct ID3D11SamplerState;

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

        float metallic = 0.0f;
        float roughness = 1.0f;
        float transmission = 0.0f;
        float thickness = 1.0f;
        float ior = 1.5f;
        float sss = 0.0f;

        float clearcoat = 0.0f;
        float clearcoatRough = 0.0f;
        float anisotropy = 0.0f;

        std::uint32_t flags = 0;

        float rimPower = 2.0f;
        float rimGain = 1.0f;
    };

    struct TexSet {
        ID3D11ShaderResourceView* base = nullptr; // albedo
        ID3D11ShaderResourceView* norm = nullptr; // normal
        ID3D11ShaderResourceView* rma = nullptr; // rough/metal/ao (or rough only)
    };

    // Note: avoid HWND in public header. Provide a native handle as void*.
    // In rr_dx11.cpp on Windows: HWND hwnd = (HWND)init.nativeWindow;
    struct InitDX11 {
        void* nativeWindow = nullptr; // expected: HWND on Windows
        int   width = 0;
        int   height = 0;
        bool  vsync = true;          // optional but recommended (endFrame uses this)
    };

    // ------------------- Renderer -------------------
    class RendererDX11 {
    public:
        RendererDX11() = default;
        ~RendererDX11();

        RendererDX11(const RendererDX11&) = delete;
        RendererDX11& operator=(const RendererDX11&) = delete;

        bool init(const InitDX11& init);
        void resize(int w, int h);
        void beginFrame(const float clear[4]);
        void endFrame();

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

    private:
        // DX11 basics
        ID3D11Device* dev_ = nullptr;
        ID3D11DeviceContext* ctx_ = nullptr;
        IDXGISwapChain* sc_ = nullptr;
        ID3D11RenderTargetView* rtv_ = nullptr;
        ID3D11Texture2D* ds_ = nullptr;
        ID3D11DepthStencilView* dsv_ = nullptr;
        ID3D11RasterizerState* rs_cullCW_ = nullptr;
        ID3D11RasterizerState* rs_flip_ = nullptr;
        int                      W_ = 0, H_ = 0;
        bool                     vsync_ = true;

        // Shaders, layout, constant/structured buffers
        ID3D11VertexShader* vs_ = nullptr;
        ID3D11PixelShader* ps_ = nullptr;
        ID3D11InputLayout* il_ = nullptr;

        ID3D11Buffer* cbFrame_ = nullptr; // b0
        ID3D11Buffer* bonesBuf_ = nullptr; // t0 structured 64B
        ID3D11ShaderResourceView* bonesSRV_ = nullptr;

        ID3D11SamplerState* sampLinear_ = nullptr; // s0
        ID3D11SamplerState* sampAniso_ = nullptr; // s1

        // Mesh (VSkinned – 64 bytes/vertex)
        ID3D11Buffer* VB_ = nullptr;
        ID3D11Buffer* IB_ = nullptr;
        unsigned int             indexCount_ = 0;

        // Camera
        std::array<float, 16> VPcm_{ 1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1 };

        // OZZ rig + animation
        RF::RigPackage          ozzPkg_;
        RF::Player              ozzPlayer_;
        int                     hipsIndex_ = -1;

        // GLTF→OZZ remap and invBind in OZZ order
        std::vector<int>                    gltfToOzz_;
        std::vector<std::array<float, 16>>  invBindGLB_OZZ_;
        rr::GLTFScene                       gltfRig_;
        rr::Pose                            gltfBind_;

        // --- helpers cloned from bench ---
        static bool readFile(const std::wstring& path, std::vector<std::uint8_t>& out);
        bool createShadersFromCSO(const std::wstring& vs, const std::wstring& ps);
        static ID3D11ShaderResourceView* LoadSRV_WIC(ID3D11Device* dev, const std::wstring& file);

        std::array<float, 16> computeMeshWorld_NoReflect(
            const rr::GLTFScene& rig,
            const rr::Pose& bind,
            bool identityGm,
            bool* outReflected = nullptr) const;

        bool buildGLBVertexBuffers(const rr::GLTFScene& rig);

        bool buildRemapAndInvBind(
            const rr::GLTFScene& rig,
            const rr::Pose& bind,
            const std::vector<std::pair<std::string, std::string>>& nameToFile);
    };

} // namespace rr
