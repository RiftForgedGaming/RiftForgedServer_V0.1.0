// rr_world.hpp — DX11 world pass interface (terrain + skybox), header-only forward decls
#pragma once

#include <array>
#include <cstdint>

struct ID3D11Device;
struct ID3D11DeviceContext;
struct ID3D11Buffer;

namespace rr {

    enum class IndexFormat : std::uint8_t { U16 = 0, U32 = 1 };

    struct TerrainDrawDX11 {
        ID3D11Buffer* vb = nullptr;
        ID3D11Buffer* ib = nullptr;

        std::uint32_t indexCount = 0;
        std::uint32_t startIndex = 0;
        std::uint32_t baseVertex = 0;

        std::uint32_t vertexStrideBytes = 0;   // must match your VB layout
        IndexFormat   indexFormat = IndexFormat::U32;

        std::array<float, 16> worldCM{
            1,0,0,0,
            0,1,0,0,
            0,0,1,0,
            0,0,0,1
        };
    };

    class WorldPassDX11 {
    public:
        WorldPassDX11() = default;
        ~WorldPassDX11() { shutdown(); }

        bool init(ID3D11Device* dev, ID3D11DeviceContext* ctx);
        void shutdown();

        void resize(int w, int h);

        void setViewProjCM(const std::array<float, 16>& vpCM);
        void setCameraPos(const std::array<float, 3>& camPos);

        void drawSkybox();
        void drawTerrain(const TerrainDrawDX11& t);

    private:
        WorldPassDX11(const WorldPassDX11&) = delete;
        WorldPassDX11& operator=(const WorldPassDX11&) = delete;

        ID3D11Device* dev_ = nullptr;
        ID3D11DeviceContext* ctx_ = nullptr;
        int                  W_ = 0;
        int                  H_ = 0;

        std::array<float, 16> VPcm_{
            1,0,0,0,
            0,1,0,0,
            0,0,1,0,
            0,0,0,1
        };
        std::array<float, 3> camPos_{ 0,0,0 };

        // Opaque impl details live in rr_dx11_world.cpp
        struct Impl;
        Impl* impl_ = nullptr;
    };

} // namespace rr
