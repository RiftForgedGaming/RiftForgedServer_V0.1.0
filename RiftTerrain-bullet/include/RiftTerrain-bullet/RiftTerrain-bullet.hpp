// RiftTerrain-bullet/include/RiftTerrain-bullet/RiftTerrain-bullet.hpp
#pragma once

#include <cstdint>
#include <string>
#include <vector>
#include <unordered_map>
#include <memory>

#include "include/RiftPhysBullet/api/IRiftPhysics.hpp" // RiftPhys::HeightfieldInfo, HeightSampleType

namespace rterrain_bullet {

    struct TileKey {
        int tx{ 0 };
        int ty{ 0 };
    };

    struct TerrainConfig {
        std::string folder = ".\\data\\terrain";

        // Contract
        int   tileSpanMeters = 4096;   // 4096m tile span
        float metersPerSample = 1.0f;  // 1m per sample
        int   chunkSpanMeters = 256;   // 256m chunk span

        // Raw layout
        int tileSamplesX = 4097; // span/mps + 1
        int tileSamplesY = 4097;

        RiftPhys::HeightSampleType sampleType = RiftPhys::HeightSampleType::F32;

        bool fileHasHeaderWH = false;
        bool borderedSamples = true;

        // HeightfieldInfo AABB hinting (Bullet uses these for internal bounds)
        float minHeight = -512.0f;
        float maxHeight = 512.0f;

        // Bullet Z-up
        int upAxis = 2;

        // Only used for U16
        float heightScale = 1.0f; // worldH = raw * heightScale

        // Optional: diamond subdivision
        bool flipQuadEdges = false;
    };

    struct ChunkKey {
        int tx{ 0 }, ty{ 0 };
        int cx{ 0 }, cy{ 0 };
    };

    // Hash helpers
    struct ChunkKeyHash {
        std::size_t operator()(const ChunkKey& k) const noexcept {
            // cheap stable mix
            std::uint64_t a = (std::uint64_t(std::uint32_t(k.tx)) << 32) ^ std::uint32_t(k.ty);
            std::uint64_t b = (std::uint64_t(std::uint32_t(k.cx)) << 32) ^ std::uint32_t(k.cy);
            return std::size_t(a ^ (b * 0x9E3779B97F4A7C15ull));
        }
    };
    inline bool operator==(const ChunkKey& a, const ChunkKey& b) noexcept {
        return a.tx == b.tx && a.ty == b.ty && a.cx == b.cx && a.cy == b.cy;
    }

    // A chunk owns the raw memory backing HeightfieldInfo::data
    struct TerrainChunk {
        ChunkKey key{};
        RiftPhys::HeightfieldInfo hf{};
        std::vector<std::uint8_t> owned; // bytes for either F32 or U16
    };

    // A tile owns the full heightmap
    struct TerrainTile {
        TileKey key{};
        std::vector<std::uint8_t> raw; // bytes for entire 4097x4097
    };

    class RiftTerrain {
    public:
        RiftTerrain() = default;

        bool init(const TerrainConfig& cfg);
        void shutdown();

        const TerrainConfig& cfg() const noexcept { return cfg_; }

        // Parse hm_{tx}_{ty}.raw from folder
        static bool ParseFilename(const std::string& name, int& outTx, int& outTy);

        // Discover tiles by scanning folder for hm_#_#.raw
        bool discover_tiles(std::vector<TileKey>& out) const;

        // Load a tile (cached). Returns nullptr if missing/corrupt.
        const TerrainTile* load_tile(int tx, int ty);

        // Release cached tile + all chunks derived from it.
        void unload_tile(int tx, int ty);

        // Get chunk hf for (tile,chunk). Chunk is cached + owns memory.
        // Returns nullptr if tile missing or chunk out of range.
        const TerrainChunk* get_chunk(int tx, int ty, int cx, int cy);

        // Utility
        int chunks_per_axis() const noexcept;
        int chunk_samples() const noexcept; // 257 when 256m span @ 1mps

        // World-space origin of a tile’s local (0,0) sample.
        // You can define your world mapping here. Common:
        // tileOrigin = (tx*tileSpan, ty*tileSpan, 0)
        void tile_origin_world(int tx, int ty, float& ox, float& oy) const noexcept;

        // World-space origin for a chunk (cx,cy) in a tile
        void chunk_origin_world(int tx, int ty, int cx, int cy, float& ox, float& oy) const noexcept;

    private:
        bool load_raw_file(const std::string& path, std::vector<std::uint8_t>& out) const;
        bool validate_tile_bytes(std::size_t bytes) const noexcept;

        const TerrainChunk* build_chunk_from_tile(const TerrainTile& tile, int cx, int cy);

        TerrainConfig cfg_{};

        // Cache
        std::unordered_map<std::uint64_t, std::unique_ptr<TerrainTile>> tiles_;
        std::unordered_map<ChunkKey, std::unique_ptr<TerrainChunk>, ChunkKeyHash> chunks_;

        bool is_bordered() const noexcept {
            // Treat 4097x4097 as bordered (4096 span + duplicated last row/col)
            return (cfg_.tileSamplesX == 4097 && cfg_.tileSamplesY == 4097);
        }

        int base_chunk_samples() const noexcept {
            // 256 @ 256m span, 1mps
            return int(cfg_.chunkSpanMeters / cfg_.metersPerSample);
        }
    };

} // namespace rterrain_bullet
