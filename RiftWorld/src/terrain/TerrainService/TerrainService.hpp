#pragma once
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>
#include <optional>

// Forward decls (you can include the real headers where you integrate)
class btHeightfieldTerrainShape;
struct btDefaultMotionState;
class btRigidBody;
class btDiscreteDynamicsWorld;

struct TerrainTileKey { int32_t x, y; };               // tile index in world space (grid coords)
inline int64_t TerrainKey(int32_t x, int32_t y) { return (int64_t(x) << 32) ^ uint32_t(y); }

struct TerrainTile {
    std::vector<float> heights; // size = W * H, row-major (y outer, x inner)
    int W = 0, H = 0;
    float metersPerSample = 1.0f;
    float minZ = 0.0f, maxZ = 0.0f; // min/max in meters (world Z)

    // world-space origin of (0,0) sample for this tile
    // For tile index (tx,ty): origin is (tx*(W-1)*mps, ty*(H-1)*mps)
    float originX = 0.0f, originY = 0.0f;
};

// Bullet objects for a tile (owned by you; helper returns raw ptrs for simplicity)
struct TerrainBulletObjects {
    btHeightfieldTerrainShape* shape = nullptr;
    btDefaultMotionState* motion = nullptr;
    btRigidBody* body = nullptr;
};

class TerrainService {
public:
    // rootDir: where your files live (e.g. "Data/Terrain")
    // file patterns: e.g. "hm_{x}_{y}.png" / "hm_{x}_{y}.raw"
    // PreferRaw: if true, try .raw first then .png; otherwise the reverse
    // heightRangeMeters: scales [0..1] normalized samples to [-0.5..+0.5]*range, then shifted by heightOffsetMeters
    void Init(std::string rootDir,
        float metersPerSample,
        int   tileRes,
        std::string pngPattern = "hm_{x}_{y}.png",
        std::string rawPattern = "hm_{x}_{y}.raw",
        bool preferRaw = true,
        float heightRangeMeters = 100.0f,
        float heightOffsetMeters = 0.0f,
        uint64_t noiseSeed = 1337);

    const TerrainTile& GetOrBuild(TerrainTileKey k);               // caches tiles
    bool Has(TerrainTileKey k) const { return cache_.count(TerrainKey(k.x, k.y)) != 0; }

    // Build Bullet heightfield + rigid body for a tile and add to world.
    // upAxis: 2 for Z-up (recommended)
    TerrainBulletObjects AddToBulletWorld(const TerrainTile& t,
        btDiscreteDynamicsWorld* world,
        int upAxis = 2,
        float friction = 0.9f);

    // Remove and delete Bullet objects created by AddToBulletWorld.
    static void RemoveFromBulletWorld(btDiscreteDynamicsWorld* world, TerrainBulletObjects& objs);

private:
    TerrainTile BuildTile(TerrainTileKey k); // loads PNG/RAW or falls back to noise

    // File loaders; return empty optional if not found or bad.
    std::optional<TerrainTile> LoadFromPNG(TerrainTileKey k) const;
    std::optional<TerrainTile> LoadFromRAW16(TerrainTileKey k) const;
	std::optional<TerrainTile> LoadFromRaw32(TerrainTileKey k) const;
    TerrainTile                BuildNoise(TerrainTileKey k) const;

    // Helpers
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

    float heightRangeMeters_ = 100.0f;
    float heightOffsetMeters_ = 0.0f;
    uint64_t seed_ = 1337;
};
