#include "pch.h"
#include "TerrainService.hpp"

#include <cstdio>
#include <cstring>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <cmath>

// stb_image (one TU defines implementation)
#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_FAILURE_STRINGS
#include "stb_image.h"

// Bullet
#include <btBulletDynamicsCommon.h>
#include <BulletCollision/CollisionShapes/btHeightfieldTerrainShape.h>
// ---------- tiny 2D FBM (value noise) ----------
namespace {
    static inline uint32_t hash_u32(uint32_t x) {
        x ^= x >> 16; x *= 0x7feb352dU; x ^= x >> 15; x *= 0x846ca68bU; x ^= x >> 16;
        return x;
    }
    static inline float rand01(uint32_t s, int x, int y) {
        uint32_t h = hash_u32(s ^ (uint32_t)x * 0x9e3779b1U ^ (uint32_t)y * 0x85ebca6bU);
        return (h & 0x00FFFFFF) / float(0x01000000);
    }
    static inline float smooth(float t) { return t * t * (3.f - 2.f * t); }
    static inline float lerp(float a, float b, float t) { return a + (b - a) * t; }
    static inline float value2(uint32_t s, float x, float y) {
        int ix = (int)std::floor(x), iy = (int)std::floor(y);
        float fx = x - ix, fy = y - iy;
        float v00 = rand01(s, ix + 0, iy + 0);
        float v10 = rand01(s, ix + 1, iy + 0);
        float v01 = rand01(s, ix + 0, iy + 1);
        float v11 = rand01(s, ix + 1, iy + 1);
        float sx = smooth(fx), sy = smooth(fy);
        float i0 = lerp(v00, v10, sx);
        float i1 = lerp(v01, v11, sx);
        return lerp(i0, i1, sy) * 2.f - 1.f;
    }
    static inline float fbm2(uint32_t s, float x, float y, int oct, float f, float lac, float gain) {
        float amp = 1.f, sum = 0.f, norm = 0.f;
        for (int i = 0; i < oct; ++i) {
            sum += value2(s + i * 1013904223u, x * f, y * f) * amp;
            norm += amp;
            f *= lac;
            amp *= gain;
        }
        return norm > 0.f ? sum / norm : 0.f; // [-1,1]
    }
}

// ---------- TerrainService ----------

void TerrainService::Init(std::string rootDir,
    float metersPerSample,
    int   tileRes,
    std::string pngPattern,
    std::string rawPattern,
    bool preferRaw,
    float heightRangeMeters,
    float heightOffsetMeters,
    uint64_t noiseSeed)
{
    root_ = std::move(rootDir);
    mps_ = metersPerSample;
    W_ = H_ = tileRes;
    pngPattern_ = std::move(pngPattern);
    rawPattern_ = std::move(rawPattern);
    preferRaw_ = preferRaw;
    heightRangeMeters_ = heightRangeMeters;
    heightOffsetMeters_ = heightOffsetMeters;
    seed_ = noiseSeed;
    cache_.clear();
}

std::string TerrainService::PathFor(const std::string& pattern, TerrainTileKey k) const {
    std::string s = pattern;
    auto sub = [&](const char* key, std::string val) {
        const size_t p = s.find(key);
        if (p != std::string::npos) s.replace(p, std::strlen(key), val);
        };
    sub("{x}", std::to_string(k.x));
    sub("{y}", std::to_string(k.y));
    std::filesystem::path p = std::filesystem::path(root_) / s;
    return p.string();
}

static bool file_exists(const std::string& p) {
    std::error_code ec; auto st = std::filesystem::status(p, ec);
    return !ec && std::filesystem::exists(st) && std::filesystem::is_regular_file(st);
}

const TerrainTile& TerrainService::GetOrBuild(TerrainTileKey k) {
    const int64_t kk = TerrainKey(k.x, k.y);
    if (auto it = cache_.find(kk); it != cache_.end()) return it->second;

    TerrainTile t = BuildTile(k);
    auto [it, _] = cache_.emplace(kk, std::move(t));
    return it->second;
}

TerrainTile TerrainService::BuildTile(TerrainTileKey k) {
    // Decide loading order
    if (preferRaw_) {
		if (auto t = LoadFromRaw32(k)) return *t;
        if (auto t = LoadFromRAW16(k)) return *t;
        if (auto t = LoadFromPNG(k))   return *t;
    }
    else {
        if (auto t = LoadFromPNG(k))   return *t;
        if (auto t = LoadFromRAW16(k)) return *t;
		if (auto t = LoadFromRaw32(k)) return *t;
    }
    // fallback: noise
    return BuildNoise(k);
}

std::optional<TerrainTile> TerrainService::LoadFromPNG(TerrainTileKey k) const {
    const std::string path = PathFor(pngPattern_, k);
    if (!file_exists(path)) return std::nullopt;

    int w = 0, h = 0, comp = 0;
    // Try 16-bit first
    stbi_uc* data8 = nullptr;
    uint16_t* data16 = stbi_load_16(path.c_str(), &w, &h, &comp, 0);
    bool is16 = (data16 != nullptr);
    if (!is16) {
        data8 = stbi_load(path.c_str(), &w, &h, &comp, 0);
        if (!data8) return std::nullopt;
    }

    // Accept grayscale or RGB(A), we’ll take the first channel
    const int channels = comp;
    if (w <= 1 || h <= 1) { if (is16) stbi_image_free(data16); else stbi_image_free(data8); return std::nullopt; }

    TerrainTile t;
    t.W = w; t.H = h;
    t.metersPerSample = mps_;
    t.originX = k.x * (t.W - 1) * t.metersPerSample;
    t.originY = k.y * (t.H - 1) * t.metersPerSample;
    t.heights.resize(size_t(w) * size_t(h));

    auto sample_norm = [&](int px, int py)->float {
        size_t idx = size_t(py) * size_t(w) + size_t(px);
        if (is16) {
            const uint16_t* p = data16 + idx * size_t(channels);
            float v = float(p[0]) / 65535.0f; // [0,1]
            return v;
        }
        else {
            const stbi_uc* p = data8 + idx * size_t(channels);
            float v = float(p[0]) / 255.0f;   // [0,1]
            return v;
        }
        };

    // Map [0,1] -> centered range -> meters
    const float half = heightRangeMeters_ * 0.5f;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            float n = sample_norm(x, y);           // [0,1]
            float m = (n - 0.5f) * (2.0f * half);  // [-half, +half]
            t.heights[size_t(y) * size_t(w) + size_t(x)] = m + heightOffsetMeters_;
        }
    }

    if (is16) stbi_image_free(data16); else stbi_image_free(data8);
    ComputeMinMax(t);
    return t;
}

std::optional<TerrainTile> TerrainService::LoadFromRAW16(TerrainTileKey k) const {
    const std::string path = PathFor(rawPattern_, k);
    if (!file_exists(path)) return std::nullopt;

    // Expect exactly (W_ * H_) 16-bit (LE) samples, grayscale
    const size_t need = size_t(W_) * size_t(H_) * sizeof(uint16_t);
    std::vector<uint8_t> buf;
    buf.resize(need);

    std::ifstream f(path, std::ios::binary);
    if (!f.good()) return std::nullopt;
    f.read(reinterpret_cast<char*>(buf.data()), std::streamsize(need));
    if (!f || f.gcount() != std::streamsize(need)) return std::nullopt;

    TerrainTile t;
    t.W = W_; t.H = H_;
    t.metersPerSample = mps_;
    t.originX = k.x * (t.W - 1) * t.metersPerSample;
    t.originY = k.y * (t.H - 1) * t.metersPerSample;
    t.heights.resize(size_t(t.W) * size_t(t.H));

    const float half = heightRangeMeters_ * 0.5f;

    const uint16_t* src = reinterpret_cast<const uint16_t*>(buf.data());
    for (int y = 0; y < t.H; ++y) {
        for (int x = 0; x < t.W; ++x) {
            size_t idx = size_t(y) * size_t(t.W) + size_t(x);
            uint16_t v = src[idx]; // little-endian on Windows VS is fine
            float n = float(v) / 65535.0f;           // [0,1]
            float m = (n - 0.5f) * (2.0f * half);    // [-half, +half]
            t.heights[idx] = m + heightOffsetMeters_;
        }
    }
    ComputeMinMax(t);
    return t;
}

std::optional<TerrainTile> TerrainService::LoadFromRaw32(TerrainTileKey k) const {
    namespace fs = std::filesystem;

    // Build the file path from the pattern WITHOUT adding an extension.
    // Example pattern: "hm_{x}_{y}"  ->  "root/hm_12_5"
    const fs::path path = PathFor(rawPattern_, k);

    const int W = W_;
    const int H = H_;
    const size_t want_bytes = static_cast<size_t>(W) * static_cast<size_t>(H) * sizeof(float);

    std::ifstream f(path, std::ios::binary);
    if (!f) return std::nullopt;

    // Strict size check (exactly W*H floats)
    f.seekg(0, std::ios::end);
    const std::streamsize sz = f.tellg();
    if (sz < 0 || static_cast<size_t>(sz) != want_bytes) {
        return std::nullopt;
    }
    f.seekg(0, std::ios::beg);

    std::vector<float> heights(static_cast<size_t>(W) * static_cast<size_t>(H));
    if (!f.read(reinterpret_cast<char*>(heights.data()), want_bytes)) {
        return std::nullopt;
    }

    TerrainTile t;
    t.W = W;
    t.H = H;
    t.metersPerSample = mps_;
    t.heights = std::move(heights);

    // World-space origin for this tile’s (0,0) sample:
    // (tx*(W-1)*mps, ty*(H-1)*mps)
    t.originX = static_cast<float>(k.x) * static_cast<float>(W - 1) * mps_;
    t.originY = static_cast<float>(k.y) * static_cast<float>(H - 1) * mps_;

    // Compute min/max in meters (no normalization; RAW32 is assumed to be meters already).
    ComputeMinMax(t);

    return t;
}
TerrainTile TerrainService::BuildNoise(TerrainTileKey k) const {
    TerrainTile t;
    t.W = W_; t.H = H_;
    t.metersPerSample = mps_;
    t.originX = k.x * (t.W - 1) * t.metersPerSample;
    t.originY = k.y * (t.H - 1) * t.metersPerSample;
    t.heights.resize(size_t(t.W) * size_t(t.H));

    // Simple FBM parameters (tweak as needed)
    const int   oct = 5;
    const float freq = 0.008f;
    const float lac = 2.0f;
    const float gain = 0.5f;

    const float half = heightRangeMeters_ * 0.5f;
    // Sample in world meters to keep tile boundaries continuous
    for (int y = 0; y < t.H; ++y) {
        for (int x = 0; x < t.W; ++x) {
            float wx = t.originX + x * t.metersPerSample;
            float wy = t.originY + y * t.metersPerSample;
            float n = fbm2(uint32_t(seed_), wx, wy, oct, freq, lac, gain); // [-1,1]
            float m = n * half;
            t.heights[size_t(y) * size_t(t.W) + size_t(x)] = m + heightOffsetMeters_;
        }
    }
    ComputeMinMax(t);
    return t;
}

void TerrainService::ComputeMinMax(TerrainTile& t) const {
    if (t.heights.empty()) { t.minZ = t.maxZ = 0.0f; return; }
    auto [mn, mx] = std::minmax_element(t.heights.begin(), t.heights.end());
    t.minZ = *mn; t.maxZ = *mx;
}

// ---------- Bullet helpers ----------

TerrainBulletObjects TerrainService::AddToBulletWorld(const TerrainTile& t,
    btDiscreteDynamicsWorld* world,
    int upAxis,
    float friction)
{
    TerrainBulletObjects out{};
    if (!world || t.W < 2 || t.H < 2 || t.heights.empty()) return out;

    // Build heightfield – we pass a pointer to float data; Bullet copies nothing,
    // so keep TerrainTile alive as long as the shape lives (we do; it’s cached).
    const bool flipQuadEdges = false;
    auto* shape = new btHeightfieldTerrainShape(
        t.W, t.H,
        static_cast<const void*>(t.heights.data()),
        /*heightScale (unused for floats)*/ 1.0f,
        t.minZ, t.maxZ,
        upAxis,
        PHY_FLOAT,
        flipQuadEdges
    );
    // Scale X/Y by metersPerSample; Z scale = 1 (heights are already meters)
    shape->setLocalScaling(btVector3(t.metersPerSample, t.metersPerSample, 1.0f));

    // Bullet centers the heightfield around local origin across X/Y.
    // We want (0,0) sample at world (originX, originY), so we offset by half-extent.
    const float halfX = (t.W - 1) * t.metersPerSample * 0.5f;
    const float halfY = (t.H - 1) * t.metersPerSample * 0.5f;

    btTransform xform; xform.setIdentity();
    xform.setOrigin(btVector3(t.originX + halfX, t.originY + halfY, 0.0f));

    auto* motion = new btDefaultMotionState(xform);

    btRigidBody::btRigidBodyConstructionInfo rbInfo(
        /*mass*/ 0.0f,
        motion,
        shape,
        btVector3(0, 0, 0)
    );
    auto* body = new btRigidBody(rbInfo);
    body->setFriction(friction);
    body->setUserIndex(0); // environment id

    world->addRigidBody(body);

    out.shape = shape;
    out.motion = motion;
    out.body = body;
    return out;
}

void TerrainService::RemoveFromBulletWorld(btDiscreteDynamicsWorld* world, TerrainBulletObjects& objs) {
    if (!world) return;
    if (objs.body) { world->removeRigidBody(objs.body); delete objs.body; objs.body = nullptr; }
    if (objs.motion) { delete objs.motion; objs.motion = nullptr; }
    if (objs.shape) { delete objs.shape; objs.shape = nullptr; }
}
