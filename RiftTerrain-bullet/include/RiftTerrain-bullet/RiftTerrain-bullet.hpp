// ============================================================================
// File: RiftTerrain-bullet/include/RiftTerrain-bullet/RiftTerrain-bullet.hpp
// Canonical Terrain (Bullet heightfields) for RiftPhys
// Canonical: Left-Handed (LH) + Y-up
//   - World up axis: +Y
//   - Ground plane: X/Z
//   - Tiles map onto world X/Z plane
//   - Heights are meters along +Y
// ============================================================================

#pragma once

#include <cstdint>
#include <string>
#include <vector>
#include <unordered_map>
#include <memory>

#include "include/RiftPhysBullet/api/IRiftPhysics.hpp"              // RiftPhys::HeightfieldInfo, HeightSampleType
#include "include/RiftShared/Physics/WorldCoords.hpp"              // canonical world invariants

namespace rterrain_bullet {

    namespace WC = RF::Shared::Physics::WorldCoords;

    static_assert(WC::kHandedness == WC::Handedness::Left, "Terrain requires canonical LH world.");
    static_assert(WC::kUpAxisIndex == 1, "Terrain requires canonical Y-up world (upAxisIndex=1).");

    // NOTE:
    // We keep tx/ty naming for compatibility, but semantically:
    //   tx => tile index along world X
    //   ty => tile index along world Z
    struct TileKey {
        int tx{ 0 };
        int ty{ 0 };
    };

    struct TerrainConfig {
        std::string folder = ".\\data\\terrain";

        // Contract (canonical world):
        // - Tiles map onto world X/Z plane (meters).
        // - Heights are meters along +Y.
        int   tileSpanMeters = 4096;   // tile world span in meters (X/Z)
        float metersPerSample = 1.0f;   // sample spacing in meters (X/Z)
        int   chunkSpanMeters = 256;    // chunk world span in meters (X/Z)

        // Raw layout (0 means auto-detect in load_tile() when headerless)
        int tileSamplesX = 4097; // bordered default: span/mps + 1
        int tileSamplesZ = 4097;

        RiftPhys::HeightSampleType sampleType = RiftPhys::HeightSampleType::F32;

        bool fileHasHeaderWH = false;
        bool borderedSamples = true; // if true, expects (span/mps + 1) samples per axis (e.g. 4097)

        // Canonical height domain in meters (world Y). Used as bounds metadata.
        float minHeight = -512.0f;
        float maxHeight = 512.0f;

        // Only used when sampleType == U16. Interprets raw sample units -> meters.
        float heightScale = 1.0f; // worldH = raw * heightScale

        // Optional: diamond subdivision switch (backend may ignore)
        bool flipQuadEdges = false;
    };

    struct ChunkKey {
        int tx{ 0 }, ty{ 0 };
        int cx{ 0 }, cy{ 0 }; // cx => chunk index along X, cy => chunk index along Z
    };

    struct ChunkKeyHash {
        std::size_t operator()(const ChunkKey& k) const noexcept {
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

    // A tile owns the full heightmap payload bytes (header excluded)
    struct TerrainTile {
        TileKey key{};
        std::vector<std::uint8_t> raw;
    };

    class RiftTerrain {
    public:
        RiftTerrain() = default;

        bool init(const TerrainConfig& cfg);
        void shutdown();

        const TerrainConfig& cfg() const noexcept { return cfg_; }

        // hm_{tx}_{ty}.raw (ty is Z-tile index under Y-up canonical)
        static bool ParseFilename(const std::string& name, int& outTx, int& outTy);

        // Scan folder for hm_#_#.raw
        bool discover_tiles(std::vector<TileKey>& out) const;

        // Load a tile (cached). Returns nullptr if missing/corrupt.
        const TerrainTile* load_tile(int tx, int ty);

        // Release cached tile + all chunks derived from it.
        void unload_tile(int tx, int ty);

        // Get chunk hf for (tile,chunk). Chunk is cached + owns memory.
        const TerrainChunk* get_chunk(int tx, int ty, int cx, int cy);

        // Utility
        int chunks_per_axis() const noexcept;
        int chunk_samples() const noexcept; // 257 when bordered at 256m span @ 1mps

        // Canonical world mapping (Y-up):
        // tile origin = (tx*tileSpanMeters, 0, ty*tileSpanMeters)
        void tile_origin_world(int tx, int ty, float& ox, float& oz) const noexcept;

        // chunk origin = tile origin + (cx*chunkSpanMeters, 0, cy*chunkSpanMeters)
        void chunk_origin_world(int tx, int ty, int cx, int cy, float& ox, float& oz) const noexcept;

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
