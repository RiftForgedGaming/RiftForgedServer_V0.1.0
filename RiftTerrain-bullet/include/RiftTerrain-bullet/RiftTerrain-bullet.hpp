// ============================================================================
// File: RiftTerrain-bullet/include/RiftTerrain-bullet/RiftTerrain-bullet.hpp
// Canonical Terrain (Bullet heightfields) for RiftPhys
// Canonical: Left-Handed (LH) + Y-up
// ============================================================================

#pragma once

#include <cstdint>
#include <string>
#include <vector>
#include <unordered_map>
#include <memory>

#include "include/RiftPhysBullet/api/IRiftPhysics.hpp"
#include "include/RiftShared/Physics/WorldCoords.hpp"

namespace rterrain_bullet {

    namespace WC = RF::Shared::Physics::WorldCoords;

    static_assert(WC::kHandedness == WC::Handedness::Left, "Terrain requires canonical LH world.");
    static_assert(WC::kUpAxisIndex == 1, "Terrain requires canonical Y-up world.");

    /**
     * @brief Deterministic key for Tile storage.
     */
    struct TileKey {
        int tx{ 0 };
        int ty{ 0 };

        // Deterministic 64-bit pack for map keys
        inline std::uint64_t pack() const noexcept {
            return (static_cast<std::uint64_t>(static_cast<std::uint32_t>(tx)) << 32) |
                static_cast<std::uint32_t>(ty);
        }
    };

    struct TerrainConfig {
        std::string folder = ".\\data\\terrain";

        // Tile/Chunk Grid Definition
        int   tileSpanMeters = 4096;
        float metersPerSample = 1.0f;
        int   chunkSpanMeters = 256;

        // Determinism Contract: Headerless files MUST match these exactly. 
        // No auto-detection allowed to prevent Server/Client desync.
        int tileSamplesX = 4097;
        int tileSamplesZ = 4097;

        RF::Physics::HeightSampleType sampleType = RF::Physics::HeightSampleType::F32;

        bool fileHasHeaderWH = false;
        bool borderedSamples = true;

        // World-space height constraints (Y-axis)
        float minHeight = -512.0f;
        float maxHeight = 512.0f;
        float heightScale = 1.0f;

        bool flipQuadEdges = false;
    };

    struct ChunkKey {
        int tx{ 0 }, ty{ 0 };
        int cx{ 0 }, cy{ 0 };
    };

    struct ChunkKeyHash {
        std::size_t operator()(const ChunkKey& k) const noexcept {
            std::uint64_t a = (static_cast<std::uint64_t>(static_cast<std::uint32_t>(k.tx)) << 32) ^ static_cast<std::uint32_t>(k.ty);
            std::uint64_t b = (static_cast<std::uint64_t>(static_cast<std::uint32_t>(k.cx)) << 32) ^ static_cast<std::uint32_t>(k.cy);
            return std::size_t(a ^ (b * 0x9E3779B97F4A7C15ull));
        }
    };

    inline bool operator==(const ChunkKey& a, const ChunkKey& b) noexcept {
        return a.tx == b.tx && a.ty == b.ty && a.cx == b.cx && a.cy == b.cy;
    }

    /**
     * @brief Bullet-ready collision data.
     * Memory Safety: 'owned' MUST outlive the btCollisionShape using hf.data.
     */
    struct TerrainChunk {
        ChunkKey key{};
        RF::Physics::HeightfieldInfo hf{};
        std::vector<std::uint8_t> owned;
    };

    struct TerrainTile {
        TileKey key{};
        std::vector<std::uint8_t> raw;
    };

    class RiftTerrain {
    public:
        RiftTerrain() = default;

        bool init(const TerrainConfig& cfg);
        void shutdown(RF::Physics::IRiftPhysics* phys);

        const TerrainConfig& cfg() const noexcept { return cfg_; }

        static bool ParseFilename(const std::string& name, int& outTx, int& outTy);

        bool discover_tiles(std::vector<TileKey>& out) const;

        const TerrainTile* load_tile(int tx, int ty);

        /**
         * @brief Safe release of tile and dependent chunks.
         * @param phys Reference to physics world to ensure actor destruction before memory free.
         */
        void unload_tile(int tx, int ty, RF::Physics::IRiftPhysics* phys);

        const TerrainChunk* get_chunk(int tx, int ty, int cx, int cy);

        // Utility mapping
        int chunks_per_axis() const noexcept;
        int chunk_samples() const noexcept;

        void tile_origin_world(int tx, int ty, float& ox, float& oz) const noexcept;
        void chunk_origin_world(int tx, int ty, int cx, int cy, float& ox, float& oz) const noexcept;
        float get_height_at(float wx, float wz);
    private:
        bool load_raw_file(const std::string& path, std::vector<std::uint8_t>& out) const;
        const TerrainChunk* build_chunk_from_tile(const TerrainTile& tile, int cx, int cy);

        bool is_bordered() const noexcept;
        int  base_chunk_samples() const noexcept;

        TerrainConfig cfg_{};

        std::unordered_map<std::uint64_t, std::unique_ptr<TerrainTile>> tiles_;
        std::unordered_map<ChunkKey, std::unique_ptr<TerrainChunk>, ChunkKeyHash> chunks_;
    };

} // namespace rterrain_bullet