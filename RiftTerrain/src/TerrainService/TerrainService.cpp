// File: RiftTerrain/include/TerrainService/TerrainService.cpp

#include "pch.h"
#include "../../include/TerrainService/TerrainService.hpp"
#include "include/RiftShared/Physics/PhysicsWorld.hpp" // if you have alias RF::PhysicsWorld, otherwise optional
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>

// ---- stb_image (one TU) ----
#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_FAILURE_STRINGS
#include "stb_image.h"

// File: RiftTerrain/include/TerrainService/TerrainService.cpp

void TerrainService::BuildHeightfieldI16(TerrainTile& t) const
{
    t.heights_i16.clear();
    if (t.heights.empty() || t.W <= 0 || t.H <= 0) return;

    // Deterministic global mapping:
    // heights_meters = hf_height_offset + hf_height_scale * i16
    // We map the configured range symmetrically around 0, then apply offset.
    const float half = heightRangeMeters_ * 0.5f;

    // Avoid division by zero; if range is bogus, force a sane scale.
    const float scale = (half > 1e-6f) ? (half / 32767.0f) : (1.0f / 32767.0f);
    const float offset = heightOffsetMeters_;

    t.hf_height_scale = scale;
    t.hf_height_offset = offset;

    t.heights_i16.resize(size_t(t.W) * size_t(t.H));

    for (size_t i = 0; i < t.heights.size(); ++i) {
        const float h = t.heights[i];

        // Convert to i16 deterministically.
        // NOTE: lrint/lround is fine here; you’re not doing “fast-math” in MSVC by default.
        const float v = (h - offset) / scale;
        long iv = std::lround(v);

        if (iv < -32767) iv = -32767;
        if (iv > 32767) iv = 32767;

        t.heights_i16[i] = static_cast<int16_t>(iv);
    }
}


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

        // Always tile-index mode
        const float stepX = (W - 1) * mps;
        const float stepY = (H - 1) * mps;

        t.originX = float(k.x) * stepX;
        t.originY = float(k.y) * stepY;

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
    patternStem_ = "hm_{x}_{y}";
    {
        // If caller passes "hm_{x}_{y}.png" you still want the stem.
        // Your current Init takes patterns already; we canonize a stem too.
        auto strip_ext = [](std::string s) {
            auto p = s.rfind('.');
            return (p == std::string::npos) ? s : s.substr(0, p);
            };
        // Use the png pattern as the canonical stem, because your env path passes stem today.
        patternStem_ = strip_ext(pngPattern_);
    }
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
    BuildHeightfieldI16(t);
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


namespace {
    static inline bool has_any_ext(const std::filesystem::path& p) {
        return p.has_extension();
    }

    static inline bool ext_ok(const std::filesystem::path& p, const TerrainScanConfig& cfg) {
        if (!p.has_extension()) return false;
        auto e = p.extension().string();
        for (auto& c : e) c = char(std::tolower((unsigned char)c));

        if (cfg.includePng && e == ".png") return true;
        if (cfg.includeRaw && (e == ".raw" || e == ".r32")) return true;
        if (cfg.includeBin && e == ".bin") return true;
        return false;
    }

    static bool parse_xy_patterned(const std::string& patternStem, const std::string& stem, int& x, int& y) {
        // 1) Strong match: contains literal x###y### pattern
        {
            std::regex re(R"(.*?x(-?\d+)[\-_]?y(-?\d+).*)", std::regex::icase);
            std::smatch m;
            if (std::regex_match(stem, m, re)) {
                x = std::stoi(m[1]);
                y = std::stoi(m[2]);
                return true;
            }
        }

        // 2) If pattern includes {x} and {y}, accept “two ints somewhere” and map order.
        const size_t px = patternStem.find("{x}");
        const size_t py = patternStem.find("{y}");
        if (px != std::string::npos && py != std::string::npos) {
            const bool firstIsX = px < py;
            std::regex re(R"(.*?(-?\d+)[^0-9\-]+(-?\d+).*)");
            std::smatch m;
            if (std::regex_match(stem, m, re)) {
                int a = std::stoi(m[1]);
                int b = std::stoi(m[2]);
                if (firstIsX) { x = a; y = b; }
                else { y = a; x = b; }
                return true;
            }
        }
        return false;
    }
}

std::vector<TerrainTileKey> TerrainService::ScanTiles(std::string patternStem, TerrainScanConfig cfg) const {
    namespace fs = std::filesystem;

    std::vector<TerrainTileKey> out;
    if (patternStem.empty()) patternStem = patternStem_.empty() ? std::string("hm_{x}_{y}") : patternStem_;

    fs::path rootPath(root_);
    if (!fs::exists(rootPath)) return out;

    std::unordered_set<int64_t> seen;
    auto push_unique = [&](int x, int y) {
        TerrainTileKey k{ x, y };
        int64_t kk = TerrainKey(k.x, k.y);
        if (seen.insert(kk).second) out.push_back(k);
        };

    for (auto& e : fs::directory_iterator(rootPath)) {
        if (!e.is_regular_file()) continue;
        const fs::path p = e.path();
        if (!ext_ok(p, cfg)) continue;

        int x = 0, y = 0;
        if (parse_xy_patterned(patternStem, p.stem().string(), x, y)) {
            push_unique(x, y);
        }
    }

    // Stable deterministic order
    std::sort(out.begin(), out.end(), [](const TerrainTileKey& a, const TerrainTileKey& b) {
        return (a.y != b.y) ? (a.y < b.y) : (a.x < b.x);
        });

    return out;
}

int TerrainService::WarmFromScan(std::string patternStem, TerrainScanConfig cfg) {
    const auto keys = ScanTiles(std::move(patternStem), cfg);
    int loaded = 0;
    for (const auto& k : keys) {
        const TerrainTile& t = GetOrBuild(k);
        if (!t.heights.empty()) ++loaded;
    }
    return loaded;
}
