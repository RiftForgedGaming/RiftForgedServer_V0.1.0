#pragma once
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>
#include <optional>

// ---- Forward decls (Bullet) ----
class btHeightfieldTerrainShape;
struct btDefaultMotionState;
class btRigidBody;
class btDiscreteDynamicsWorld;

// ---- Keys / tiles ----
struct TerrainTileKey { int32_t x{}, y{}; };
inline int64_t TerrainKey(int32_t x, int32_t y) { return (int64_t(x) << 32) ^ uint32_t(y); }

struct TerrainTile {
    // Height samples, row-major (y outer, x inner), length = W * H
    std::vector<float> heights;
    int   W = 0, H = 0;                 // samples per side
    float metersPerSample = 1.0f;       // XY spacing
    float minZ = 0.0f, maxZ = 0.0f;     // range (meters)
    // World-space position of sample (0,0) for this tile
    float originX = 0.0f, originY = 0.0f;
};

// Bullet lifetime bundle (owned by caller)
struct TerrainBulletObjects {
    btHeightfieldTerrainShape* shape = nullptr;
    btDefaultMotionState* motion = nullptr;
    btRigidBody* body = nullptr;
};

class TerrainService {
public:
    // rootDir: directory root for assets (e.g. "Terrains")
    // pngPattern/rawPattern: e.g. "hm_{x}_{y}.png" / "hm_{x}_{y}.raw"
    // preferRaw: try RAW first when true
    // heightRangeMeters/heightOffsetMeters: used for PNG/RAW16 only (normalize -> meters)
    // RAW32 is already meters (no scaling/offset applied).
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

    // Build Bullet heightfield + rigid body and add to world (Z-up by default).
    TerrainBulletObjects AddToBulletWorld(const TerrainTile& t,
        btDiscreteDynamicsWorld* world,
        int upAxis = 2,
        float friction = 0.9f);

    // Remove + delete objects created by AddToBulletWorld.
    static void RemoveFromBulletWorld(btDiscreteDynamicsWorld* world, TerrainBulletObjects& objs);

private:
    TerrainTile BuildTile(TerrainTileKey k);
    std::optional<TerrainTile> LoadFromPNG(TerrainTileKey k) const;
    std::optional<TerrainTile> LoadFromRAW16(TerrainTileKey k) const;
    std::optional<TerrainTile> LoadFromRaw32(TerrainTileKey k) const; // floats in meters
    TerrainTile                BuildNoise(TerrainTileKey k) const;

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
};
