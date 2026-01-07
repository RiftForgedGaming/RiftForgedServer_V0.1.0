#pragma once
#include <array>
#include <string>
#include <memory>
#include <filesystem>

namespace rr {
    struct MaterialCPU;
    struct TexSet;
    struct TerrainDrawDX11; // From rr_world.hpp

    class IRiftRenderer {
    public:
        virtual ~IRiftRenderer() = default;

        // --- Core Lifecycle ---
        virtual bool init(HWND hwnd, int width, int height) = 0;
        virtual void resize(int w, int h) = 0;
        virtual void beginFrame(const float clear[4]) = 0;
        virtual void endFrame() = 0;

        // --- Transform State (Column-Major, LH, Y-Up) ---
        virtual void setViewProjCM(const std::array<float, 16>& vp) = 0;
        virtual void setCameraPos(const std::array<float, 3>& pos) = 0;

        // --- High Level Scene Drawing ---
        virtual void drawSkybox() = 0;
        virtual void drawTerrain(const TerrainDrawDX11& t) = 0;

        // IdentityGm handles the bone-space vs world-space toggle
        virtual void drawSkinned(
            const std::array<float, 16>& worldCM,
            const MaterialCPU& mat,
            const TexSet& tex,
            bool identityGm = false
        ) = 0;

        // --- Resource Loading ---
        // Returns true if asset is successfully mapped to internal buffers
        virtual bool loadMainModel(const std::filesystem::path& path) = 0;
    };

    std::unique_ptr<IRiftRenderer> CreateRendererDX11();
}