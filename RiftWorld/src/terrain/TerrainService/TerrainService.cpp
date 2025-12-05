#include "pch.h"
#include "TerrainService.hpp"
#include "include/RiftShared/PhysicsWorld.hpp" // if you have alias RF::PhysicsWorld, otherwise optional

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>

// ---- stb_image (one TU) ----
#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_FAILURE_STRINGS
#include "stb_image.h"

// ===================== tiny 2D FBM (value noise) =====================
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

    // If key looks like a *sample origin* (e.g. 4096,0) use 1*mps steps; else tile index -> (W-1)*mps.
    static inline void init_tile_common(TerrainTile& t, TerrainTileKey k, int W, int H, float mps) {
        t.W = W; t.H = H; t.metersPerSample = mps;

        const bool sampleOrigin =
            (std::abs(k.x) >= W) || (std::abs(k.y) >= H) ||
            ((W > 1 && (k.x % W == 0)) || (H > 1 && (k.y % H == 0)));

        const float stepX = sampleOrigin ? (1.0f * mps) : ((W - 1) * mps);
        const float stepY = sampleOrigin ? (1.0f * mps) : ((H - 1) * mps);

        t.originX = static_cast<float>(k.x) * stepX;
        t.originY = static_cast<float>(k.y) * stepY;
    }

    static inline bool file_exists(const std::string& p) {
        std::error_code ec; auto st = std::filesystem::status(p, ec);
        return !ec && std::filesystem::exists(st) && std::filesystem::is_regular_file(st);
    }
} // anon

// ===================== TerrainService =====================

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

const TerrainTile& TerrainService::GetOrBuild(TerrainTileKey k) {
    const int64_t kk = TerrainKey(k.x, k.y);
    if (auto it = cache_.find(kk); it != cache_.end()) return it->second;
    TerrainTile t = BuildTile(k);
    auto [it, _] = cache_.emplace(kk, std::move(t));
    return it->second;
}

TerrainTile TerrainService::BuildTile(TerrainTileKey k) {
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
    return BuildNoise(k);
}

std::optional<TerrainTile> TerrainService::LoadFromPNG(TerrainTileKey k) const {
    const std::string path = PathFor(pngPattern_, k);
    if (!file_exists(path)) return std::nullopt;

    int w = 0, h = 0, comp = 0;
    stbi_uc* data8 = nullptr;
    uint16_t* data16 = stbi_load_16(path.c_str(), &w, &h, &comp, 0);
    const bool is16 = (data16 != nullptr);
    if (!is16) {
        data8 = stbi_load(path.c_str(), &w, &h, &comp, 0);
        if (!data8) return std::nullopt;
    }
    if (w <= 1 || h <= 1) {
        if (is16) stbi_image_free(data16); else stbi_image_free(data8);
        return std::nullopt;
    }

    TerrainTile t;
    init_tile_common(t, k, w, h, mps_);
    t.heights.resize(size_t(w) * size_t(h));

    auto sample_norm = [&](int px, int py)->float {
        size_t idx = size_t(py) * size_t(w) + size_t(px);
        if (is16) {
            const uint16_t* p = data16 + idx * size_t(comp);
            return float(p[0]) / 65535.0f;
        }
        else {
            const stbi_uc* p = data8 + idx * size_t(comp);
            return float(p[0]) / 255.0f;
        }
        };

    const float half = heightRangeMeters_ * 0.5f;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            float n = sample_norm(x, y);
            float m = (n - 0.5f) * (2.0f * half);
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

    const size_t need = size_t(W_) * size_t(H_) * sizeof(uint16_t);
    std::vector<uint8_t> buf(need);

    std::ifstream f(path, std::ios::binary);
    if (!f.good()) return std::nullopt;
    f.read(reinterpret_cast<char*>(buf.data()), std::streamsize(need));
    if (!f || f.gcount() != std::streamsize(need)) return std::nullopt;

    TerrainTile t;
    init_tile_common(t, k, W_, H_, mps_);
    t.heights.resize(size_t(t.W) * size_t(t.H));

    const float half = heightRangeMeters_ * 0.5f;
    const uint16_t* src = reinterpret_cast<const uint16_t*>(buf.data());
    for (int y = 0; y < t.H; ++y) {
        for (int x = 0; x < t.W; ++x) {
            size_t idx = size_t(y) * size_t(t.W) + size_t(x);
            float n = float(src[idx]) / 65535.0f;
            float m = (n - 0.5f) * (2.0f * half);
            t.heights[idx] = m + heightOffsetMeters_;
        }
    }
    ComputeMinMax(t);
    return t;
}

std::optional<TerrainTile> TerrainService::LoadFromRaw32(TerrainTileKey k) const {
    namespace fs = std::filesystem;
    const fs::path path = PathFor(rawPattern_, k); // pattern must include extension, e.g. ".raw"

    const int W = W_;
    const int H = H_;
    const size_t want_bytes = size_t(W) * size_t(H) * sizeof(float);

    std::ifstream f(path, std::ios::binary);
    if (!f) return std::nullopt;

    f.seekg(0, std::ios::end);
    const std::streamsize sz = f.tellg();
    if (sz < 0 || size_t(sz) != want_bytes) return std::nullopt;
    f.seekg(0, std::ios::beg);

    std::vector<float> heights(size_t(W) * size_t(H));
    if (!f.read(reinterpret_cast<char*>(heights.data()), want_bytes)) return std::nullopt;

    TerrainTile t;
    init_tile_common(t, k, W, H, mps_); // auto-detects sample-origin keys like 4096,0
    t.heights = std::move(heights);     // RAW32 already meters
    ComputeMinMax(t);
    return t;
}

TerrainTile TerrainService::BuildNoise(TerrainTileKey k) const {
    TerrainTile t;
    init_tile_common(t, k, W_, H_, mps_);
    t.heights.resize(size_t(t.W) * size_t(t.H));

    const int   oct = 5;
    const float freq = 0.008f;
    const float lac = 2.0f;
    const float gain = 0.5f;
    const float half = heightRangeMeters_ * 0.5f;

    for (int y = 0; y < t.H; ++y) {
        for (int x = 0; x < t.W; ++x) {
            float wx = t.originX + x * t.metersPerSample;
            float wy = t.originY + y * t.metersPerSample;
            float n = fbm2(uint32_t(seed_), wx, wy, oct, freq, lac, gain); // [-1,1]
            t.heights[size_t(y) * size_t(t.W) + size_t(x)] = n * half + heightOffsetMeters_;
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

TerrainPhysObjects TerrainService::AddToPhysicsWorld(
    const TerrainTile& t,
    RiftPhysRust::World& world,
    float friction)
{
    TerrainPhysObjects out{};

    if (!world.IsValid() || t.W < 2 || t.H < 2 || t.heights.empty()) {
        return out;
    }

    // Axis-aligned box that covers the tile’s XY footprint and Z range
    const float halfX = (t.W - 1) * t.metersPerSample * 0.5f;
    const float halfY = (t.H - 1) * t.metersPerSample * 0.5f;
    const float centerX = t.originX + halfX;
    const float centerY = t.originY + halfY;

    const float zCenter = 0.5f * (t.minZ + t.maxZ);
    const float halfZ = 0.5f * (t.maxZ - t.minZ);

    if (halfX <= 0.f || halfY <= 0.f || halfZ <= 0.f) {
        return out;
    }

    std::cout << "[terrain] tile WH=(" << t.W << "," << t.H
        << ") mps=" << t.metersPerSample
        << " minZ=" << t.minZ << " maxZ=" << t.maxZ
        << " zCenter=" << zCenter
        << " origin=(" << t.originX << "," << t.originY << ")\n";

    RPhysBoxBodyDesc desc{};

    // Pose (world space)
    desc.pose.pos.x = centerX;
    desc.pose.pos.y = centerY;
    desc.pose.pos.z = zCenter;

    desc.pose.rot.x = 0.0f;
    desc.pose.rot.y = 0.0f;
    desc.pose.rot.z = 0.0f;
    desc.pose.rot.w = 1.0f;

    // Static terrain: zero velocity
    desc.vel.lin.x = 0.0f;
    desc.vel.lin.y = 0.0f;
    desc.vel.lin.z = 0.0f;

    desc.vel.ang.x = 0.0f;
    desc.vel.ang.y = 0.0f;
    desc.vel.ang.z = 0.0f;

    // Half extents
    desc.hx = halfX;
    desc.hy = halfY;
    desc.hz = halfZ;

    // Static body
    desc.mass = 0.0f;
    desc.body_type = RPHYS_BODY_STATIC;

    // Material – map "friction" to both static/dynamic for now
    desc.material.mu_static = friction;
    desc.material.mu_dynamic = friction;
    desc.material.restitution = 0.0f;

    // Optional: tag the body with something (0 is fine if you don’t care)
    desc.user_tag = 0u;

    const std::uint32_t bodyId = world.AddBox(desc);
    if (bodyId != 0u) {
        out.bodyIds.push_back(bodyId);
    }

    return out;
}

void TerrainService::RemoveFromPhysicsWorld(
    RiftPhysRust::World& world,
    TerrainPhysObjects& objs)
{
    for (std::uint32_t id : objs.bodyIds) {
        if (id != 0u) {
            world.RemoveBody(id);
        }
    }
    objs.bodyIds.clear();
}

