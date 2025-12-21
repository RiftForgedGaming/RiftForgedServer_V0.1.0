// File: RiftTerrain/include/TerrainService/TerrainService.hpp

#pragma once
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>
#include <optional>
#include <regex>
#include <unordered_set>
#include "include/RiftShared/Math.hpp"


// ---- Scanning / discovery ----
struct TerrainScanConfig {
    bool includePng = true;
    bool includeRaw = true;   // .raw/.r32/.bin
    bool includeBin = true;
    bool preferRawFirst = true; // matches your preferRaw_ intent; affects which extension is “canonical”
};

// ---- Keys / tiles ----
struct TerrainTileKey { int32_t x{}, y{}; };

inline int64_t TerrainKey(int32_t x, int32_t y) {
    return (int64_t(x) << 32) ^ uint32_t(y);
}

struct TerrainTile {
    // Height samples in meters (existing)
    std::vector<float> heights;
    int   W = 0, H = 0;
    float metersPerSample = 1.0f;
    float minZ = 0.0f, maxZ = 0.0f;
    float originX = 0.0f, originY = 0.0f;

    std::vector<int16_t> heights_i16; // row-major, length = W*H
    float hf_height_scale = 0.0f;     // meters per i16 unit
    float hf_height_offset = 0.0f;    // meters bias (same as your heightOffsetMeters_)
};

class TerrainService {
public:
    void Init(std::string rootDir,
        float metersPerSample,
        int   tileRes,
        std::string pngPattern = "hm_{x}_{y}.png",
        std::string rawPattern = "hm_{x}_{y}.raw",
        bool  preferRaw = true,
        float heightRangeMeters = 100.0f,
        float heightOffsetMeters = 0.0f,
        uint64_t noiseSeed = 1337);

    const TerrainTile& GetOrBuild(TerrainTileKey k);
    bool Has(TerrainTileKey k) const { return cache_.count(TerrainKey(k.x, k.y)) != 0; }
    // Returns discovered tiles based on the service root_ + pattern.
   // Uses the *pattern stem* (e.g. "hm_{x}_{y}") and will match:
   //  - explicit x/y tokens in filename like "...x12_y-3..."
   //  - stem containing two ints if the pattern includes {x} and {y}
    std::vector<TerrainTileKey> ScanTiles(std::string patternStem = "", TerrainScanConfig cfg = {}) const;

    // Convenience: scan + warm cache (loads metadata + heights through GetOrBuild).
    // Returns number of successfully warmed tiles.
    int WarmFromScan(std::string patternStem = "", TerrainScanConfig cfg = {});

    float HeightRangeMeters() const { return heightRangeMeters_; }
    float HeightOffsetMeters() const { return heightOffsetMeters_; }

    // Optional: expose current init pattern stem (no extension)
    const std::string& PatternStem() const { return patternStem_; }
private:
    TerrainTile BuildTile(TerrainTileKey k);
    std::optional<TerrainTile> LoadFromPNG(TerrainTileKey k) const;
    std::optional<TerrainTile> LoadFromRAW16(TerrainTileKey k) const;
    std::optional<TerrainTile> LoadFromRaw32(TerrainTileKey k) const; // floats in meters
    TerrainTile                BuildNoise(TerrainTileKey k) const;
    
    void BuildHeightfieldI16(TerrainTile& t) const;

    std::string PathFor(const std::string& pattern, TerrainTileKey k) const;
    void        ComputeMinMax(TerrainTile& t) const;

private:
    std::unordered_map<int64_t, TerrainTile> cache_;

    std::string root_;
    std::string pngPattern_;
    std::string rawPattern_;
    bool        preferRaw_ = true;

    int   W_ = 256, H_ = 256;
    float mps_ = 1.0f;

    float    heightRangeMeters_ = 100.0f;
    float    heightOffsetMeters_ = 0.0f;
    uint64_t seed_ = 1337;

    std::string patternStem_; // store "hm_{x}_{y}" separately from pngPattern_/rawPattern_
    
};
