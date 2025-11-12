// RiftForgedClient — DX11-only (BGFX ripped out, stubs in place)

#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS
#endif
#define NOMINMAX
#define SDL_MAIN_HANDLED

#include <sdl2/SDL.h>
#include <sdl2/SDL_syswm.h>
#include <spdlog/spdlog.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <optional>
#include <regex>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <fstream>
#include <cstdlib>
#include <algorithm>
#include <memory>
#include <deque>
#include <limits>

// ozz public API
#include <ozz/base/io/archive.h>
#include <ozz/base/io/stream.h>
#include <ozz/base/span.h>
#include <ozz/base/maths/soa_transform.h>
#include <ozz/base/maths/soa_float4x4.h>
#include <ozz/animation/runtime/skeleton.h>
#include <ozz/animation/runtime/animation.h>
#include <ozz/animation/runtime/sampling_job.h>
#include <ozz/animation/runtime/local_to_model_job.h>

// DX math helpers (used to transpose viewProj into column-major for your renderer)
#include <DirectXMath.h>

#include "include/RiftRenderer/rr_dx11.hpp"
#include "include/RiftAnimations/RiftAnimations.hpp"

// ---------- RiftNet / RFH includes ----------
#include "../RiftNet/include/RiftNet/RiftClient.hpp"
#include "../RiftNet/utilities/Logger/Logger.hpp"
#include "../RiftNet/utilities/TimerResolution/TimerResolution.hpp"
#include "../RiftHandler/src/core/c2s_messages/c2s_messages.hpp"
#include "../RiftHandler/src/core/serialization/rfh_wire_core.hpp"
#include "../RiftHandler/src/core/serialization/rfh_pack_bridge.hpp"
#include "../RiftHandler/src/core/serialization/client_c2s_pack_shims.hpp"
#include "../RiftSyncServer/src/core/Server/RFH_Wire_Decode/rfh_wire_decode.hpp"
// --- DX11 helpers (for terrain+sky immediate pass) ---
#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "d3dcompiler.lib")
using Microsoft::WRL::ComPtr;

namespace RWire = ::RiftHandler::Wire;
namespace C2S = ::RiftHandler::C2S;

// ---------- stb_image ----------
#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_LINEAR
#define STBI_NO_HDR
#define STBI_NO_FAILURE_STRINGS
#include "stb_image.h"

// --- RPAK + GLTF ---
#include "include/rpak.hpp"
#define TINYGLTF_NO_STB_IMAGE
#define TINYGLTF_NO_STB_IMAGE_WRITE
#define TINYGLTF_IMPLEMENTATION
#include "include/tiny_gltf.h"

static HRESULT LoadCSO(const std::wstring& path, std::vector<uint8_t>& out) {
    FILE* f = nullptr;
    if (_wfopen_s(&f, path.c_str(), L"rb") != 0 || !f) return E_FAIL;
    fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
    if (sz <= 0) { fclose(f); return E_FAIL; }
    out.resize((size_t)sz);
    fread(out.data(), 1, out.size(), f);
    fclose(f);
    return S_OK;
}

static_assert((uint16_t)RWire::Kind::S2C_ProgressHUD == 0x2810, "S2C_ProgressHUD must be 0x2810");
static std::atomic<bool> g_shutting_down{ false };

// ======================= Small math helpers (no bgfx/bx) =======================
static inline void mtxIdentity(float M[16]) {
    std::memset(M, 0, 16 * sizeof(float));
    M[0] = 1; M[5] = 1; M[10] = 1; M[15] = 1;
}
static inline void mtxTranslate(float out[16], float x, float y, float z) {
    mtxIdentity(out);
    out[12] = x; out[13] = y; out[14] = z;
}
static inline void mtxScale(float out[16], float sx, float sy, float sz) {
    std::memset(out, 0, 16 * sizeof(float));
    out[0] = sx; out[5] = sy; out[10] = sz; out[15] = 1;
}
static inline void mtxRotateY(float out[16], float angle) {
    mtxIdentity(out);
    float c = std::cos(angle), s = std::sin(angle);
    out[0] = c; out[2] = s;
    out[8] = -s; out[10] = c;
}
// Corrected Row-Major mtxMul
static inline void mtxMul(float out[16], const float A[16], const float B[16]) {
    float r[16];
    for (int i_row = 0; i_row < 4; ++i_row) {
        for (int i_col = 0; i_col < 4; ++i_col) {
            // New value for out[row][col]
            float sum = 0.0f;
            // Dot product of A's row and B's column
            for (int k = 0; k < 4; ++k) {
                // A[row][k] * B[k][col]
                sum += A[i_row * 4 + k] * B[k * 4 + i_col];
            }
            r[i_row * 4 + i_col] = sum;
        }
    }
    std::memcpy(out, r, sizeof(r));
}
static constexpr float kCameraNear = 0.1f;
static constexpr float kCameraFar = 6000.0f;
// ======================= UI stubs (HUD/text/rects) =======================
// These do nothing for now. Replace with your own DX11 immediate UI later.
static inline uint32_t RGBA(uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) {
    return (uint32_t(a) << 24) | (uint32_t(b) << 16) | (uint32_t(g) << 8) | uint32_t(r);
}
static inline void SetUIOrtho(uint16_t, uint16_t) {}
static inline void DrawRect2D(float, float, float, float, uint32_t) {}
static inline void DrawBar2D(float, float, float, float, float, uint32_t, uint32_t) {}
static inline void DrawTextDbg(int, int, const char*, uint32_t = 0xFFFFFFFF) {}

// ======================= Net / wire =======================
struct MiniT { float px{}, py{}, pz{}, yaw{}; uint8_t hp{}, will{}; };

struct TokenBucket {
    double rate_per_s{ 30.0 }, burst{ 8.0 }, tokens{ 1.0 };
    std::chrono::steady_clock::time_point last = std::chrono::steady_clock::now();
    bool consume(double n = 1.0) {
        auto now = std::chrono::steady_clock::now();
        double dt = std::chrono::duration<double>(now - last).count(); last = now;
        tokens = std::min(burst, tokens + dt * rate_per_s);
        if (tokens >= n) { tokens -= n; return true; }
        return false;
    }
};

static inline uint16_t rd16(const uint8_t* p) { return uint16_t(p[0]) | (uint16_t(p[1]) << 8); }
static inline uint32_t rd32(const uint8_t* p) { return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24); }
static inline uint16_t le16(const uint8_t* p) { return rd16(p); }
static inline uint32_t le32(const uint8_t* p) { return rd32(p); }

#pragma pack(push,1)
struct WireHeaderRFH_Legacy { uint32_t magic; uint16_t version; uint16_t kind; uint32_t payload; };
#pragma pack(pop)
static constexpr uint32_t RFH_MAGIC = 0x01484652u;

struct ParsedHeader {
    bool ok = false; uint16_t kind = 0, version = 0; uint32_t length = 0; size_t body_off = 0;
};
static ParsedHeader TryParseHeaderBoth(const uint8_t* data, size_t len) {
    ParsedHeader ph;
    if (len >= 8) {
        uint16_t kind = le16(data + 0), ver = le16(data + 2); uint32_t l = le32(data + 4);
        if (ver == RWire::kVersion && 8ull + l <= len) { ph = { true,kind,ver,l,8 }; return ph; }
    }
    if (len >= 12) {
        uint32_t magic = le32(data + 0); uint16_t ver = le16(data + 4); uint16_t kind = le16(data + 6); uint32_t l = le32(data + 8);
        if (magic == RFH_MAGIC && 12ull + l <= len) { ph = { true,kind,ver,l,12 }; return ph; }
    }
    return ph;
}

// ======================= Ozz bridge helpers =======================
static inline void OzzToF16(const ozz::math::Float4x4& M, float out[16]) {
    out[0] = ozz::math::GetX(M.cols[0]); out[1] = ozz::math::GetY(M.cols[0]); out[2] = ozz::math::GetZ(M.cols[0]); out[3] = ozz::math::GetW(M.cols[0]);
    out[4] = ozz::math::GetX(M.cols[1]); out[5] = ozz::math::GetY(M.cols[1]); out[6] = ozz::math::GetZ(M.cols[1]); out[7] = ozz::math::GetW(M.cols[1]);
    out[8] = ozz::math::GetX(M.cols[2]); out[9] = ozz::math::GetY(M.cols[2]); out[10] = ozz::math::GetZ(M.cols[2]); out[11] = ozz::math::GetW(M.cols[2]);
    out[12] = ozz::math::GetX(M.cols[3]); out[13] = ozz::math::GetY(M.cols[3]); out[14] = ozz::math::GetZ(M.cols[3]); out[15] = ozz::math::GetW(M.cols[3]);
}

// ======================= Terrain data (loader only) =======================
// We keep your RAW32 loader + bounds, but do not render yet.
// Wire this into rr::RendererDX11 later, or replace with your own terrain pass.

struct TileKey { int x{}, y{}; bool operator==(const TileKey& o)const { return x == o.x && y == o.y; } };
struct TileKeyHash { size_t operator()(const TileKey& k) const noexcept { return (size_t(uint32_t(k.x)) << 1) ^ size_t(uint32_t(k.y) * 0x9e3779b1u); } };

struct TerrainCfg {
    std::string root = "Terrains";
    int   res = 4096;
    float mps = 1.0f;
    std::string pattern = "hm_{x}_{y}.raw";
    float heightRange = 1.0f;    // RAW32 is meters by default
    float heightOffset = 0.0f;
    int   stride = 16;
};

static bool try_getenv(const char* name, std::string& out) {
#if defined(_WIN32)
    char* buf = nullptr; size_t len = 0; if (_dupenv_s(&buf, &len, name) == 0 && buf) { out.assign(buf); free(buf); return true; } return false;
#else
    if (const char* v = std::getenv(name)) { out.assign(v); return true; } return false;
#endif
}
static bool g_flipRows = false;

static bool parseXY(const TerrainCfg& cfg, const std::string& stem, int& x, int& y) {
    // Try "...x<num>_y<num>..." first
    {
        std::regex re(R"(.*?x(-?\d+)[\-_]?y(-?\d+).*)", std::regex::icase); std::smatch m;
        if (std::regex_match(stem, m, re)) { x = std::stoi(m[1]); y = std::stoi(m[2]); return true; }
    }
    // Fallback: find two numbers in order
    {
        std::regex re(R"(.*?(-?\d+)[^0-9]+(-?\d+).*)"); std::smatch m;
        if (std::regex_match(stem, m, re)) { x = std::stoi(m[1]); y = std::stoi(m[2]); return true; }
    }
    return false;
}
static TerrainCfg readTerrainCfgFromEnv(int argc, char** argv) {
    TerrainCfg c; std::string v;
    if (try_getenv("RIFT_TERRAIN_ROOT", v))      c.root = v;
    if (try_getenv("RIFT_TERRAIN_RES", v))       c.res = std::max(2, std::atoi(v.c_str()));
    if (try_getenv("RIFT_TERRAIN_MPS", v))       c.mps = (float)std::atof(v.c_str());
    if (try_getenv("RIFT_TERRAIN_PATTERN", v))   c.pattern = v;
    if (try_getenv("RIFT_TERRAIN_HEIGHTRNG", v)) c.heightRange = (float)std::atof(v.c_str());
    if (try_getenv("RIFT_TERRAIN_HOFF", v))      c.heightOffset = (float)std::atof(v.c_str());
    for (int i = 1; i < argc; ++i) {
        if (std::strncmp(argv[i], "--stride=", 9) == 0)     c.stride = std::max(1, std::atoi(argv[i] + 9));
        if (std::strncmp(argv[i], "--terrains=", 11) == 0)  c.root = argv[i] + 11;
    }
    return c;
}
static std::string fmtPattern(std::string s, int x, int y) {
    auto repl = [&](const char* key, std::string v) { size_t p = s.find(key); if (p != std::string::npos) s.replace(p, std::strlen(key), v); };
    repl("{x}", std::to_string(x)); repl("{y}", std::to_string(y)); return (std::filesystem::path(s)).string();
}
static std::vector<TileKey> scanTiles(const TerrainCfg& cfg) {
    namespace fs = std::filesystem; std::vector<TileKey> out; std::unordered_set<long long> seen;
    if (!fs::exists(cfg.root)) return out;
    auto make = [&](int x, int y) { long long kk = ((long long)x << 32) ^ (unsigned long long)y; if (seen.insert(kk).second) out.push_back({ x,y }); };
    for (auto& e : fs::directory_iterator(cfg.root)) {
        if (!e.is_regular_file()) continue; auto p = e.path(); int x = 0, y = 0; if (parseXY(cfg, p.stem().string(), x, y)) make(x, y);
    }
    std::sort(out.begin(), out.end(), [](auto& a, auto& b) { if (a.y != b.y) return a.y < b.y; return a.x < b.x; });
    return out;
}
struct FloatTile {
    int W = 0, H = 0;
    float mps = 1.0f;
    float originX = 0, originY = 0;
    std::vector<float> h;

    // NEW:
    float hScale = 1.0f;
    float hOffset = 0.0f;
};

static std::optional<FloatTile> loadRAW32(const TerrainCfg& cfg,
    const TileKey& k,
    const std::filesystem::path& file) {
    std::ifstream f(file, std::ios::binary); if (!f.good()) return std::nullopt;
    const size_t need = size_t(cfg.res) * size_t(cfg.res) * sizeof(float);
    f.seekg(0, std::ios::end); if ((size_t)f.tellg() != need) return std::nullopt; f.seekg(0, std::ios::beg);
    FloatTile t;
    t.W = cfg.res; t.H = cfg.res; t.mps = cfg.mps; t.h.resize(size_t(t.W) * size_t(t.H));
    if (!f.read(reinterpret_cast<char*>(t.h.data()), need)) return std::nullopt;

    t.originX = float(k.x) * float(t.W) * t.mps;
    t.originY = float(k.y) * float(t.H) * t.mps;

    // NEW: mirror server’s hrng/hoff
    t.hScale = cfg.heightRange;
    t.hOffset = cfg.heightOffset;

    // (Optional instrumentation)
    float rmin = FLT_MAX, rmax = -FLT_MAX;
    for (float v : t.h) { rmin = std::min(rmin, v); rmax = std::max(rmax, v); }
    bool looksNormalized = (rmin >= -0.01f && rmax <= 1.01f);
    t.hScale = looksNormalized ? cfg.heightRange : 1.0f;
    t.hOffset = cfg.heightOffset;
    spdlog::info("[terrain] RAW32 loaded '{}' ({}x{}) raw=[{},{}] scale={} off={} world=[{},{}]",
        file.string(), t.W, t.H,
        rmin, rmax, t.hScale, t.hOffset,
        rmin * t.hScale + t.hOffset, rmax * t.hScale + t.hOffset);

    return t;
}
struct LoadedTile { TileKey key; FloatTile tile; };
static std::vector<LoadedTile> g_tiles;

struct TerrainBounds {
    bool  ready{ false };
    float minX{ 0 }, minZ{ 0 }, maxX{ 0 }, maxZ{ 0 };
    float sizeX{ 0 }, sizeZ{ 0 };
};
static TerrainBounds g_tb;

static void computeTerrainBounds() {
    if (g_tiles.empty()) { g_tb = TerrainBounds{}; return; }
    float minX = std::numeric_limits<float>::max(), minZ = std::numeric_limits<float>::max();
    float maxX = -std::numeric_limits<float>::max(), maxZ = -std::numeric_limits<float>::max();
    for (const auto& lt : g_tiles) {
        const auto& ft = lt.tile;
        float x0 = ft.originX, z0 = ft.originY, x1 = x0 + ft.W * ft.mps, z1 = z0 + ft.H * ft.mps;
        minX = std::min(minX, x0); minZ = std::min(minZ, z0); maxX = std::max(maxX, x1); maxZ = std::max(maxZ, z1);
    }
    g_tb.minX = minX; g_tb.minZ = minZ; g_tb.maxX = maxX; g_tb.maxZ = maxZ;
    g_tb.sizeX = std::max(1e-3f, maxX - minX); g_tb.sizeZ = std::max(1e-3f, maxZ - minZ); g_tb.ready = true;
    spdlog::info("[terrain] world bounds: X[{},{}] Z[{},{}] size=({}, {})", g_tb.minX, g_tb.maxX, g_tb.minZ, g_tb.maxZ, g_tb.sizeX, g_tb.sizeZ);
}
// Bilinear height sample in world XZ (uses first loaded tile for now).
static bool SampleTerrainHeight(float wx, float wz, float& outY) {
    if (g_tiles.empty()) { outY = 0.0f; return false; }
    const FloatTile& t = g_tiles.front().tile;

    auto H = [&](int x, int z)->float {
        x = std::clamp(x, 0, t.W - 1);
        z = std::clamp(z, 0, t.H - 1);
        int rz = g_flipRows ? (t.H - 1 - z) : z;
        float raw = t.h[(size_t)rz * (size_t)t.W + (size_t)x];
        return t.hOffset + raw * t.hScale;      // <--- apply scale/offset
        };

    float fx = (wx - t.originX) / t.mps;
    float fz = (wz - t.originY) / t.mps;
    int x0 = (int)std::floor(fx), z0 = (int)std::floor(fz);
    int x1 = x0 + 1, z1 = z0 + 1;
    float tx = fx - x0, tz = fz - z0;

    float h00 = H(x0, z0), h10 = H(x1, z0);
    float h01 = H(x0, z1), h11 = H(x1, z1);
    outY = (1.0f - tz) * ((1.0f - tx) * h00 + tx * h10)
        + tz * ((1.0f - tx) * h01 + tx * h11);
    return true;
}

// Rendering stubs for terrain (no-op)
enum class CullMode { Off, CullCW, CullCCW };
struct TerrainMesh { /* placeholder for DX11 VB/IB later */ };
static std::vector<TerrainMesh> loadAllTerrainMeshes(const TerrainCfg& cfg, bool /*flipWinding*/) {
    using namespace std::filesystem; std::vector<TerrainMesh> meshes; g_tiles.clear();
    auto keys = scanTiles(cfg);
    for (const auto& k : keys) {
        path base = path(cfg.root) / fmtPattern(cfg.pattern, k.x, k.y);
        std::optional<FloatTile> ft;
        { std::ifstream f(base, std::ios::binary); if (f.good()) ft = loadRAW32(cfg, k, base); }
        if (!ft) {
            for (auto ext : { ".raw",".r32",".bin" }) {
                path p = base; p += ext; std::ifstream f(p, std::ios::binary);
                if (f.good()) { ft = loadRAW32(cfg, k, p); if (ft) break; }
            }
        }
        if (ft) g_tiles.push_back({ k,*ft });
        else    spdlog::warn("[terrain] skip tile {},{}", k.x, k.y);
    }
    computeTerrainBounds();
    spdlog::info("[terrain] total meshes: {}", g_tiles.size());
    return meshes; // empty for now — drawTerrain() is a stub
}


// ======================= Projectiles / tracks (no rendering) =======================
enum class RKind { Actor, Projectile, Unknown };
static constexpr uint32_t kProjectileIdMask = 0x80000000u;
static inline bool isProjectileId(uint32_t id) { return (id & kProjectileIdMask) != 0; }

struct Track {
    float px{}, pz{}, py{};      // last seen (note: stored x,z,y to mirror your prior mapping)
    float motionYaw{ 0 };
    double firstSeen = 0, lastSeen = 0;
    RKind kind = RKind::Unknown;
};
static std::unordered_map<uint32_t, Track> g_track;

static inline double nowSeconds() {
    using clk = std::chrono::steady_clock;
    static auto t0 = clk::now();
    return std::chrono::duration<double>(clk::now() - t0).count();
}
static inline bool barsLookProjectile(const MiniT& t) {
    return (uint16_t(t.hp) + uint16_t(t.will)) <= 64;
}
static void classify(uint32_t id, const MiniT& t, double now) {
    auto& tr = g_track[id];
    const bool first = (tr.firstSeen == 0);
    if (isProjectileId(id)) {
        if (first) { tr.firstSeen = tr.lastSeen = now; tr.px = t.px; tr.pz = t.pz; tr.py = t.py; }
        tr.kind = RKind::Projectile;
        const float dx = t.px - tr.px, dz = t.py - tr.py;
        if (dx * dx + dz * dz > 1e-8f) tr.motionYaw = std::atan2(dx, dz);
        tr.px = t.px; tr.pz = t.pz; tr.py = t.py; tr.lastSeen = now; return;
    }
    if (first) {
        tr.firstSeen = tr.lastSeen = now; tr.px = t.px; tr.pz = t.pz; tr.py = t.py; tr.kind = RKind::Actor; return;
    }
    const float dx = t.px - tr.px, dz = t.py - tr.py;
    if (dx * dx + dz * dz > 1e-8f) tr.motionYaw = std::atan2(dx, dz);
    tr.px = t.px; tr.pz = t.pz; tr.py = t.py; tr.lastSeen = now;
}
static void UpdateTracksForFrame(const std::unordered_map<uint32_t, MiniT>& ents) {
    const double now = nowSeconds();
    for (const auto& kv : ents) classify(kv.first, kv.second, now);
}

// ======================= Net state =======================
struct TxWorker {
    struct Item { std::vector<uint8_t> bytes; RWire::Kind kind; bool priority{ false }; };
    void start(RiftClientHandle h) { stop(); handle_ = h; running_.store(true); worker_ = std::jthread([this](std::stop_token st) { run(st); }); }
    void stop() { running_.store(false); { std::lock_guard<std::mutex> lk(m_); queue_.clear(); } cv_.notify_all(); if (worker_.joinable()) worker_.request_stop(); }
    void on_disconnect() { std::lock_guard<std::mutex> lk(m_); queue_.clear(); }
    void enqueue(std::vector<uint8_t>&& frame, RWire::Kind kind, bool priority) {
        if (!running_.load()) return; Item it{ std::move(frame),kind,priority }; std::lock_guard<std::mutex> lk(m_);
        if (queue_.size() >= kMaxQueue) { auto itDrop = std::find_if(queue_.begin(), queue_.end(), [](const Item& i) {return !i.priority; }); if (itDrop != queue_.end()) queue_.erase(itDrop); else return; }
        queue_.push_back(std::move(it)); cv_.notify_one();
    }
private:
    void run(std::stop_token st) {
        while (!st.stop_requested()) {
            Item item;
            {
                std::unique_lock<std::mutex> lk(m_);
                cv_.wait(lk, [&] {return !queue_.empty() || st.stop_requested() || !running_.load(); });
                if (st.stop_requested() || !running_.load()) break;
                item = std::move(queue_.front()); queue_.pop_front();
            }
            if (handle_ && !item.bytes.empty()) rift_client_send(handle_, item.bytes.data(), (uint32_t)item.bytes.size());
        }
    }
    static constexpr size_t kMaxQueue = 256;
    RiftClientHandle handle_{ nullptr };
    std::jthread worker_; std::atomic<bool> running_{ false };
    std::mutex m_; std::condition_variable cv_; std::deque<Item> queue_;
};
static TxWorker g_tx;

class NetPump {
public: void start(RiftClientHandle h) { stop(); handle_ = h; running_.store(true); worker_ = std::jthread([this](std::stop_token st) { while (!st.stop_requested() && running_.load()) { if (handle_) (void)rift_client_poll(handle_, 1); std::this_thread::sleep_for(std::chrono::milliseconds(0)); } }); }
      void stop() { running_.store(false); if (worker_.joinable()) worker_.request_stop(); }
private: RiftClientHandle handle_{ nullptr }; std::atomic<bool> running_{ false }; std::jthread worker_;
};
static NetPump g_rx;

struct NetState {
    RiftClientHandle h = nullptr;
    std::atomic<bool> connected{ false };
    std::array<uint8_t, 16> sessionSid{}; bool hasSessionSid{ false };
    std::mutex inbox_mtx; std::vector<std::vector<uint8_t>> inbox;
    std::unordered_map<uint32_t, MiniT> ents;

    std::atomic<uint64_t> my_id{ 0 };
    std::atomic<double> rtt_ms{ -1.0 };
    std::atomic<uint64_t> snaps_this_sec{ 0 };
    uint64_t snaps_last_sec{ 0 };
    std::chrono::steady_clock::time_point sec_tick = std::chrono::steady_clock::now();

    TokenBucket turnLimiter{ 90.0,12.0,1.0 };
    TokenBucket moveLimiter{ 30.0, 8.0,1.0 };
    TokenBucket actionLimiter{ 15.0,6.0,1.0 };

    uint32_t input_seq{ 0 }; bool join_sent{ false }; bool hello_sent{ false };
    uint8_t activeLoadout{ 0 }; bool activeSetB{ false };

    std::chrono::steady_clock::time_point last_packet = std::chrono::steady_clock::now();
    std::chrono::steady_clock::time_point last_input = std::chrono::steady_clock::now();
    std::chrono::steady_clock::time_point last_my_seen = std::chrono::steady_clock::now();
    std::atomic<bool> awaiting_respawn{ false };
    std::atomic<bool> idle_overlay{ false };
    std::atomic<bool> reconnect_inflight{ false };

    std::chrono::steady_clock::time_point last_snapshot = std::chrono::steady_clock::now();
    std::chrono::steady_clock::time_point last_pong = std::chrono::steady_clock::now();
    double lowSnapAccumS = 0.0;
    std::chrono::steady_clock::time_point last_reconnect = std::chrono::steady_clock::now();
    int reconnect_attempts = 0;
};

static ParsedHeader TryKind(const std::vector<uint8_t>& bytes) { return TryParseHeaderBoth(bytes.data(), bytes.size()); }
template<class Msg>
static void TxPackSend(const Msg& m, bool priority = false) {
    std::vector<uint8_t> out; out.reserve(128);
    ::RiftHandler::Pack(out, m);
    auto ph = TryKind(out);
    g_tx.enqueue(std::move(out), ph.ok ? (RWire::Kind)ph.kind : RWire::Kind(0), priority);
}
static void SendRawFrame(RWire::Kind kind, const void* body, uint32_t blen) {
    std::vector<uint8_t> out; out.reserve(8 + blen);
    ::RiftHandler::Wire::Header hh{ (uint16_t)kind, ::RiftHandler::Wire::kVersion, blen };
    ::RiftHandler::Wire::PackHeader(out, hh);
    if (blen && body) { const uint8_t* p = (const uint8_t*)body; out.insert(out.end(), p, p + blen); }
    g_tx.enqueue(std::move(out), kind, true);
}
static void SendSessionToken(const std::array<uint8_t, 16>& sid) { SendRawFrame(RWire::Kind::C2S_SessionToken, sid.data(), 16u); }

static bool DecodeSnapshot(const uint8_t* body, size_t blen, std::unordered_map<uint32_t, MiniT>& out) {
    if (blen < 18) return false;
    uint16_t count = le16(body + 16);
    size_t need = 18u + size_t(count) * 22u;
    if (blen < need) return false;
    out.clear();
    const uint8_t* p = body + 18;
    for (uint16_t i = 0; i < count; ++i, p += 22) {
        uint32_t id; float px, py, pz, yaw; uint16_t anim16 = le16(p + 20);
        std::memcpy(&id, p + 0, 4);
        std::memcpy(&px, p + 4, 4);
        std::memcpy(&py, p + 8, 4);
        std::memcpy(&pz, p + 12, 4);
        std::memcpy(&yaw, p + 16, 4);
        uint8_t hp = uint8_t((anim16 >> 8) & 0xFF), will = uint8_t(anim16 & 0xFF);
        out[id] = MiniT{ px,py,pz,yaw,hp,will };
    }
    return true;
}

// ======================= Ozz rig/player + GLB + RendererDX11 =======================
static RF::RigPackage gRigPkg;
static RF::Player     gAnimPlayer;
static std::vector<std::array<float, 16>> g_invBindF16;

static void BuildInvBindFromRest() {
    const int J = gRigPkg.rig.numJoints();
    if (J <= 0) { spdlog::error("[ozz] skeleton has zero joints; cannot build invBind"); return; }
    g_invBindF16.assign(J, {});
    std::vector<ozz::math::Float4x4> bindGlobals(J);
    ozz::animation::LocalToModelJob l2m{};
    l2m.skeleton = &gRigPkg.rig.skeleton;
    l2m.input = gRigPkg.rig.skeleton.joint_rest_poses();
    l2m.output = ozz::make_span(bindGlobals);
    l2m.root = nullptr;
    l2m.Run();
    for (int j = 0; j < J; ++j) {
        // Convert to float[16] and invert via simple Gauss-Jordan? For now use DirectXMath inverse on row-major copy.
        float M[16]; OzzToF16(bindGlobals[j], M);
        // Invert column-major 4x4 using DirectXMath (transpose to row-major matrix, invert, transpose back).
        using namespace DirectX;
        XMMATRIX m = XMLoadFloat4x4(reinterpret_cast<const XMFLOAT4X4*>(M));
        // Note: Ozz Float4x4 is column-major; our XMFLOAT4X4 is treated row-major by XM; so transpose in/out:
        m = XMMatrixTranspose(m);
        XMVECTOR det;
        XMMATRIX inv = XMMatrixInverse(&det, m);
        inv = XMMatrixTranspose(inv);
        XMStoreFloat4x4(reinterpret_cast<XMFLOAT4X4*>(g_invBindF16[(size_t)j].data()), inv);
    }
    spdlog::info("[ozz] built invBindF16: {}", (int)g_invBindF16.size());
}

// ======================= Simple UI overlays (stubs using no bgfx) =======================
static bool     g_hasProgress = false;
static uint16_t g_resLevel = 1; static uint32_t g_resXP = 0, g_resXPMax = 1;
static uint16_t g_classLevel = 1; static uint32_t g_classXP = 0, g_classXPMax = 1;
struct InventoryRowC { uint64_t iid{ 0 }; uint32_t defId{ 0 }; uint8_t where{ 0 }, a{ 0 }, b{ 0 }, c{ 0 }; };
static std::vector<InventoryRowC> g_invRows;
static bool g_showInv = false, g_invSticky = false; static double g_invShowUntil = 0.0;
static inline double NowS() { using clk = std::chrono::steady_clock; static auto t0 = clk::now(); return std::chrono::duration<double>(clk::now() - t0).count(); }

static void DrawInventoryOverlay(uint16_t, uint16_t, uint8_t activeLoadout, bool activeSetB) {
    if (!g_showInv) return; if (NowS() > g_invShowUntil && !g_invSticky) { g_showInv = false; return; }
    // Stub: log summary. Replace with DX11 overlay later.
    spdlog::info("[inv/UI] show panel  rows={}  Active L{} {}", (unsigned)g_invRows.size(), (unsigned)activeLoadout, activeSetB ? "B" : "A");
}
static void DrawProgressBarsTopCenter(uint16_t, uint16_t) {
    if (!g_hasProgress) return;
    spdlog::info("[hud] Resonance L{} {}/{}  | Class L{} {}/{}",
        (unsigned)g_resLevel, g_resXP, g_resXPMax,
        (unsigned)g_classLevel, g_classXP, g_classXPMax);
}
static void DrawHUD_MyBars(const std::unordered_map<uint32_t, MiniT>& ents, uint32_t myId) {
    auto it = ents.find(myId); if (it == ents.end()) return;
    const MiniT& me = it->second;
    float hpFrac = float(me.hp) / 255.0f, willFrac = float(me.will) / 255.0f;
    (void)hpFrac; (void)willFrac; // Stub; no drawing
}

// ======================= Glue helpers =======================
static void GracefulLogout(NetState& st) {
    g_shutting_down.store(true);
    g_tx.stop(); g_rx.stop();
    if (st.h) {
        rift_client_disconnect(st.h);
        for (int i = 0; i < 10; ++i) { (void)rift_client_poll(st.h, 5); std::this_thread::sleep_for(std::chrono::milliseconds(5)); }
        rift_client_destroy(st.h); st.h = nullptr;
    }
    st.connected.store(false);
}

static std::array<uint8_t, 16> parseGuidStringToBytes(const std::string& in) {
    auto hex = [](char c)->int { if (c >= '0' && c <= '9') return c - '0'; c |= 0x20; if (c >= 'a' && c <= 'f') return 10 + (c - 'a'); return -1; };
    std::string s; s.reserve(32); for (char c : in) { if (c == '{' || c == '}' || c == '-' || c == ' ')continue; s.push_back(c); }
    if (s.size() != 32) return {};
    auto read_u32 = [&](int off) { uint32_t v = 0; for (int i = 0; i < 8; i++) v = (v << 4) | uint32_t(hex(s[off + i])); return v; };
    auto read_u16 = [&](int off) { uint16_t v = 0; for (int i = 0; i < 4; i++) v = (uint16_t)((v << 4) | uint16_t(hex(s[off + i]))); return v; };
    auto read_u8 = [&](int off) { return (uint8_t)((hex(s[off]) << 4) | hex(s[off + 1])); };
    uint32_t data1 = read_u32(0); uint16_t data2 = read_u16(8), data3 = read_u16(12);
    uint8_t d4[8]; for (int i = 0; i < 8; i++) d4[i] = read_u8(16 + 2 * i);
    std::array<uint8_t, 16> out{};
    out[0] = (uint8_t)(data1 & 0xFF); out[1] = (uint8_t)((data1 >> 8) & 0xFF); out[2] = (uint8_t)((data1 >> 16) & 0xFF); out[3] = (uint8_t)((data1 >> 24) & 0xFF);
    out[4] = (uint8_t)(data2 & 0xFF); out[5] = (uint8_t)((data2 >> 8) & 0xFF);
    out[6] = (uint8_t)(data3 & 0xFF); out[7] = (uint8_t)((data3 >> 8) & 0xFF);
    for (int i = 0; i < 8; i++) out[8 + i] = d4[i];
    return out;
}
// ===============================================================
// DX11 Terrain (flat green) + Skybox (gradient) immediate pass
// ===============================================================
namespace simpledx {
    static HRESULT Compile(const char* src, const char* entry, const char* target, Microsoft::WRL::ComPtr<ID3DBlob>& blob) {
        UINT flags = D3DCOMPILE_ENABLE_STRICTNESS;
#if defined(_DEBUG)
        flags |= D3DCOMPILE_DEBUG | D3DCOMPILE_SKIP_OPTIMIZATION;
#else
        flags |= D3DCOMPILE_OPTIMIZATION_LEVEL3;
#endif
        Microsoft::WRL::ComPtr<ID3DBlob> err;
        HRESULT hr = D3DCompile(src, std::strlen(src), nullptr, nullptr, nullptr, entry, target, flags, 0, blob.GetAddressOf(), err.GetAddressOf());
        if (FAILED(hr) && err) spdlog::error("D3DCompile {} {}: {}", entry, target, (const char*)err->GetBufferPointer());
        return hr;
    }

    struct VSConstants { DirectX::XMFLOAT4X4 mvp; };
    static ComPtr<ID3D11VertexShader>  g_vsTerrain, g_vsSky;
    static ComPtr<ID3D11PixelShader>   g_psTerrain, g_psSky;
    static ComPtr<ID3D11InputLayout>   g_ilPosNorm, g_ilSky;
    static ComPtr<ID3D11Buffer>        g_cbVS;
    static ComPtr<ID3D11Buffer>        g_vbTerrain, g_ibTerrain;
    static UINT                        g_terrainIndexCount = 0;
    static ComPtr<ID3D11RasterizerState> g_rsCullNone, g_rsCullFront, g_rsCullBack;
    static ComPtr<ID3D11DepthStencilState> g_dssLessEqual, g_dssLess, g_dssSkyNoDepth;
    static DirectX::XMFLOAT4X4 g_lastVPRow{};
    static bool                        g_ready = false;
    static Microsoft::WRL::ComPtr<ID3D11RasterizerState> g_rsCullNoneCCW, g_rsCullFrontCCW, g_rsCullBackCCW;
    static Microsoft::WRL::ComPtr<ID3D11RasterizerState> g_rsWireNoneCCW; // debug
    // Very small HLSL (compiled at runtime)
    static const char* VS_TERRAIN_SRC = R"(
cbuffer VSConstants : register(b0) { float4x4 mvp; }
struct VSIn { float3 p:POSITION; float3 n:NORMAL; };
struct VSOut{ float4 sv:SV_POSITION; float3 n:NORMAL; };
VSOut main(VSIn i){
    VSOut o; o.sv = mul(mvp, float4(i.p,1)); o.n = i.n; return o;
}
)";
    static const char* PS_TERRAIN_SRC = R"(
struct PSIn{ float4 sv:SV_POSITION; float3 n:NORMAL; };
float4 main(PSIn i) : SV_Target {
    float l = saturate(0.25 + 0.75*dot(normalize(i.n), normalize(float3(0.4,1,0.2))));
    return float4(0.15, 0.45, 0.18, 1) * l; // flat green lit a bit
}
)";

    static const char* VS_SKY_SRC = R"(
cbuffer VSConstants : register(b0) { float4x4 mvp; }
struct VSIn { float3 p:POSITION; };
struct VSOut{ float4 sv:SV_POSITION; float3 dir:TEXCOORD0; };
VSOut main(VSIn i){
    VSOut o; o.sv = mul(mvp, float4(i.p,1)); o.dir = i.p; return o;
}
)";
    static const char* PS_SKY_SRC = R"(
struct PSIn{ float4 sv:SV_POSITION; float3 dir:TEXCOORD0; };
float4 main(PSIn i) : SV_Target {
    float y = saturate(i.dir.y*0.5 + 0.5);
    float3 top = float3(0.06,0.08,0.12);   // deep blue
    float3 mid = float3(0.20,0.28,0.42);   // sky blue
    float3 col = lerp(top, mid, y);
    return float4(col, 1);
}
)";

    // Minimal cube for sky (unit cube)
    static const float SKY_CUBE_POS[36 * 3] = {
        // +X
        1,-1,-1, 1, 1,-1, 1, 1, 1,  1,-1,-1, 1, 1, 1, 1,-1, 1,
        // -X
       -1,-1,-1,-1,-1, 1,-1, 1, 1, -1,-1,-1,-1, 1, 1,-1, 1,-1,
       // +Y
      -1, 1,-1, 1, 1,-1, 1, 1, 1, -1, 1,-1, 1, 1, 1,-1, 1, 1,
      // -Y
     -1,-1,-1,-1,-1, 1, 1,-1, 1, -1,-1,-1, 1,-1, 1, 1,-1,-1,
     // +Z
    -1,-1, 1, 1,-1, 1, 1, 1, 1, -1,-1, 1, 1, 1, 1,-1, 1, 1,
    // -Z
   -1,-1,-1,-1, 1,-1, 1, 1,-1, -1,-1,-1, 1, 1,-1, 1,-1,-1
    };
    static ComPtr<ID3D11Buffer> g_vbSky;
    static UINT                  g_skyVertCount = 36;

    // Build terrain VB/IB from first loaded tile (stride already applied in your cfg)
    static void BuildTerrainVBIB(const FloatTile& t, ID3D11Device* dev, int stride) {
        struct V { float x, y, z; float nx, ny, nz; };

        auto H = [&](int x, int z)->float {
            x = std::clamp(x, 0, t.W - 1);
            z = std::clamp(z, 0, t.H - 1);
            int rz = g_flipRows ? (t.H - 1 - z) : z;
            float raw = t.h[(size_t)rz * (size_t)t.W + (size_t)x];
            return t.hOffset + raw * t.hScale;      // <--- apply scale/offset
            };

        const int VX = 1 + (t.W - 1) / stride;
        const int VZ = 1 + (t.H - 1) / stride;
        std::vector<V> verts; verts.reserve(VX * VZ);

        const float dx = float(stride) * t.mps;
        const float dz = float(stride) * t.mps;

        for (int j = 0; j < VZ; ++j) {
            int y = j * stride;
            for (int i = 0; i < VX; ++i) {
                int x = i * stride;
                float wx = t.originX + x * t.mps;
                float wz = t.originY + y * t.mps;

                float hC = H(x, y);
                float hL = H(x - stride, y);
                float hR = H(x + stride, y);
                float hD = H(x, y - stride);
                float hU = H(x, y + stride);

                float dhdx = (hR - hL) / (2.0f * dx);
                float dhdz = (hU - hD) / (2.0f * dz);

                DirectX::XMVECTOR n = DirectX::XMVector3Normalize(
                    DirectX::XMVectorSet(-dhdx, 1.0f, -dhdz, 0.0f));
                DirectX::XMFLOAT3 nf; DirectX::XMStoreFloat3(&nf, n);
                verts.push_back({ wx, hC, wz, nf.x, nf.y, nf.z });
            }
        }
        std::vector<uint32_t> idx;
        const int quadsX = VX - 1, quadsZ = VZ - 1;
        idx.reserve(quadsX * quadsZ * 6);
        for (int z = 0; z < quadsZ; ++z) {
            for (int x = 0; x < quadsX; ++x) {
                uint32_t v0 = z * VX + x;
                uint32_t v1 = v0 + 1;
                uint32_t v2 = (z + 1) * VX + x;
                uint32_t v3 = v2 + 1;
                idx.push_back(v0); idx.push_back(v2); idx.push_back(v1);
                idx.push_back(v1); idx.push_back(v2); idx.push_back(v3);

            }
        }
        g_terrainIndexCount = (UINT)idx.size();

        D3D11_BUFFER_DESC vb{}; vb.ByteWidth = (UINT)(verts.size() * sizeof(V));
        vb.Usage = D3D11_USAGE_DEFAULT; vb.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        D3D11_SUBRESOURCE_DATA vinit{ verts.data(), 0, 0 };
        dev->CreateBuffer(&vb, &vinit, g_vbTerrain.ReleaseAndGetAddressOf());

        D3D11_BUFFER_DESC ib{}; ib.ByteWidth = (UINT)(idx.size() * sizeof(uint32_t));
        ib.Usage = D3D11_USAGE_DEFAULT; ib.BindFlags = D3D11_BIND_INDEX_BUFFER;
        D3D11_SUBRESOURCE_DATA iinit{ idx.data(), 0, 0 };
        dev->CreateBuffer(&ib, &iinit, g_ibTerrain.ReleaseAndGetAddressOf());
    }

    // Create sky VB
    static void BuildSkyVB(ID3D11Device* dev) {
        D3D11_BUFFER_DESC bd{}; bd.ByteWidth = sizeof(SKY_CUBE_POS);
        bd.Usage = D3D11_USAGE_DEFAULT; bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        D3D11_SUBRESOURCE_DATA init{ (const void*)SKY_CUBE_POS, 0, 0 };
        dev->CreateBuffer(&bd, &init, g_vbSky.ReleaseAndGetAddressOf());
    }

    static void BuildStates(ID3D11Device* dev) {
        // CW = front (D3D default)
        {
            D3D11_RASTERIZER_DESC rs{};
            rs.FillMode = D3D11_FILL_SOLID;
            rs.FrontCounterClockwise = FALSE; // CW is front
            rs.CullMode = D3D11_CULL_NONE;   dev->CreateRasterizerState(&rs, g_rsCullNone.ReleaseAndGetAddressOf());
            rs.CullMode = D3D11_CULL_FRONT;  dev->CreateRasterizerState(&rs, g_rsCullFront.ReleaseAndGetAddressOf());
            rs.CullMode = D3D11_CULL_BACK;   dev->CreateRasterizerState(&rs, g_rsCullBack.ReleaseAndGetAddressOf());
        }
        // CCW = front (typical for RH +Y-up content)
        {
            D3D11_RASTERIZER_DESC rs{};
            rs.FillMode = D3D11_FILL_SOLID;
            rs.FrontCounterClockwise = TRUE; // CCW is front
            rs.CullMode = D3D11_CULL_NONE;   dev->CreateRasterizerState(&rs, g_rsCullNoneCCW.ReleaseAndGetAddressOf());
            rs.CullMode = D3D11_CULL_FRONT;  dev->CreateRasterizerState(&rs, g_rsCullFrontCCW.ReleaseAndGetAddressOf());
            rs.CullMode = D3D11_CULL_BACK;   dev->CreateRasterizerState(&rs, g_rsCullBackCCW.ReleaseAndGetAddressOf());

            // wireframe (debug)
            rs.FillMode = D3D11_FILL_WIREFRAME;
            rs.CullMode = D3D11_CULL_NONE;
            dev->CreateRasterizerState(&rs, g_rsWireNoneCCW.ReleaseAndGetAddressOf());
        }

        // depth states (keep yours)
        D3D11_DEPTH_STENCIL_DESC dss{};
        dss.DepthEnable = TRUE;
        dss.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
        dss.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
        dev->CreateDepthStencilState(&dss, g_dssLessEqual.ReleaseAndGetAddressOf());
        dss.DepthFunc = D3D11_COMPARISON_LESS;
        dev->CreateDepthStencilState(&dss, g_dssLess.ReleaseAndGetAddressOf());

        D3D11_DEPTH_STENCIL_DESC sd{};
        sd.DepthEnable = FALSE;
        sd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
        sd.DepthFunc = D3D11_COMPARISON_ALWAYS;
        dev->CreateDepthStencilState(&sd, g_dssSkyNoDepth.ReleaseAndGetAddressOf());
    }


    // Compile tiny shaders + layouts + CB
    static std::wstring g_shaderDir = L".\\data\\shaders\\hlsl\\";
    // or set via env/CLI to your actual path

    static HRESULT BuildShaders(ID3D11Device* dev) {
        using Microsoft::WRL::ComPtr;
        HRESULT hr = S_OK;

        std::vector<uint8_t> vsTerrCSO, psTerrCSO, vsSkyCSO, psSkyCSO;
        ComPtr<ID3DBlob> vsTerrBlob, psTerrBlob, vsSkyBlob, psSkyBlob;

        auto loadOrCompileVS = [&](const wchar_t* path, const char* src, ComPtr<ID3DBlob>& blob, std::vector<uint8_t>& cso) -> HRESULT {
            if (SUCCEEDED(LoadCSO(path, cso)) && !cso.empty()) {
                return D3DCreateBlob(cso.size(), blob.ReleaseAndGetAddressOf()) == S_OK
                    ? (memcpy(blob->GetBufferPointer(), cso.data(), cso.size()), S_OK) : E_FAIL;
            }
            return Compile(src, "main", "vs_5_0", blob);
            };
        auto loadOrCompilePS = [&](const wchar_t* path, const char* src, ComPtr<ID3DBlob>& blob, std::vector<uint8_t>& cso) -> HRESULT {
            if (SUCCEEDED(LoadCSO(path, cso)) && !cso.empty()) {
                return D3DCreateBlob(cso.size(), blob.ReleaseAndGetAddressOf()) == S_OK
                    ? (memcpy(blob->GetBufferPointer(), cso.data(), cso.size()), S_OK) : E_FAIL;
            }
            return Compile(src, "main", "ps_5_0", blob);
            };

        // Terrain shaders
        if (FAILED(loadOrCompileVS((g_shaderDir + L"vs_terrain.cso").c_str(), VS_TERRAIN_SRC, vsTerrBlob, vsTerrCSO))) return E_FAIL;
        if (FAILED(loadOrCompilePS((g_shaderDir + L"ps_terrain.cso").c_str(), PS_TERRAIN_SRC, psTerrBlob, psTerrCSO))) return E_FAIL;

        // Sky shaders
        if (FAILED(loadOrCompileVS((g_shaderDir + L"vs_sky.cso").c_str(), VS_SKY_SRC, vsSkyBlob, vsSkyCSO))) return E_FAIL;
        if (FAILED(loadOrCompilePS((g_shaderDir + L"ps_sky.cso").c_str(), PS_SKY_SRC, psSkyBlob, psSkyCSO))) return E_FAIL;

        // Create shader objects
        if (FAILED(dev->CreateVertexShader(vsTerrBlob->GetBufferPointer(), vsTerrBlob->GetBufferSize(), nullptr, g_vsTerrain.ReleaseAndGetAddressOf()))) return E_FAIL;
        if (FAILED(dev->CreatePixelShader(psTerrBlob->GetBufferPointer(), psTerrBlob->GetBufferSize(), nullptr, g_psTerrain.ReleaseAndGetAddressOf()))) return E_FAIL;
        if (FAILED(dev->CreateVertexShader(vsSkyBlob->GetBufferPointer(), vsSkyBlob->GetBufferSize(), nullptr, g_vsSky.ReleaseAndGetAddressOf()))) return E_FAIL;
        if (FAILED(dev->CreatePixelShader(psSkyBlob->GetBufferPointer(), psSkyBlob->GetBufferSize(), nullptr, g_psSky.ReleaseAndGetAddressOf()))) return E_FAIL;

        // Input layouts from the VS bytecode
        D3D11_INPUT_ELEMENT_DESC posnorm[] = {
            {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,0,  D3D11_INPUT_PER_VERTEX_DATA,0},
            {"NORMAL",  0,DXGI_FORMAT_R32G32B32_FLOAT,0,12, D3D11_INPUT_PER_VERTEX_DATA,0}
        };
        if (FAILED(dev->CreateInputLayout(posnorm, 2, vsTerrBlob->GetBufferPointer(), vsTerrBlob->GetBufferSize(), g_ilPosNorm.ReleaseAndGetAddressOf()))) return E_FAIL;

        D3D11_INPUT_ELEMENT_DESC posonly[] = {
            {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,0, D3D11_INPUT_PER_VERTEX_DATA,0}
        };
        if (FAILED(dev->CreateInputLayout(posonly, 1, vsSkyBlob->GetBufferPointer(), vsSkyBlob->GetBufferSize(), g_ilSky.ReleaseAndGetAddressOf()))) return E_FAIL;

        // Constant buffer
        D3D11_BUFFER_DESC cbd{}; cbd.ByteWidth = sizeof(VSConstants);
        cbd.Usage = D3D11_USAGE_DEFAULT; cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        if (FAILED(dev->CreateBuffer(&cbd, nullptr, g_cbVS.ReleaseAndGetAddressOf()))) return E_FAIL;

        return S_OK;
    }


    
    // Call once after tiles are loaded
    static void Init(ID3D11Device* dev, const std::vector<LoadedTile>& tiles, int stride) {
        if (g_ready) return;
        if (FAILED(BuildShaders(dev))) { spdlog::error("[dx] BuildShaders failed"); return; }
        BuildStates(dev);
        if (!tiles.empty()) BuildTerrainVBIB(tiles.front().tile, dev, stride);
        BuildSkyVB(dev);
        g_ready = true;
    }


    static void SetMVP(ID3D11DeviceContext* ctx,
        const DirectX::XMFLOAT4X4& vpRow,      // holds P*V (row-major)
        const DirectX::XMMATRIX& model = DirectX::XMMatrixIdentity())
    {
        using namespace DirectX;
        const XMMATRIX PV_row = XMLoadFloat4x4(&vpRow);        // P*V
        const XMMATRIX PVM_row = XMMatrixMultiply(PV_row, model); // (P*V)*M
        DirectX::XMFLOAT4X4 PVM_cm;
        XMStoreFloat4x4(&PVM_cm, XMMatrixTranspose(PVM_row));   // column-major for HLSL
        VSConstants cb{ PVM_cm };
        ctx->UpdateSubresource(g_cbVS.Get(), 0, nullptr, &cb, 0, 0);
    }


    void DrawSky(ID3D11DeviceContext* ctx) {
        if (!g_vbSky) return;
        UINT stride = sizeof(float) * 3, offset = 0;
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->IASetInputLayout(g_ilSky.Get());
        ID3D11Buffer* vb = g_vbSky.Get();
        ctx->IASetVertexBuffers(0, 1, &vb, &stride, &offset);
        ctx->VSSetShader(g_vsSky.Get(), nullptr, 0);
        ctx->PSSetShader(g_psSky.Get(), nullptr, 0);
        ctx->VSSetConstantBuffers(0, 1, g_cbVS.GetAddressOf());

        // No depth for sky; cull FRONT so we see the inside of the big cube
        ctx->OMSetDepthStencilState(g_dssSkyNoDepth.Get(), 0);
        ctx->RSSetState(g_rsCullFront.Get());
        ctx->Draw(g_skyVertCount, 0);

        // Restore defaults
        ctx->OMSetDepthStencilState(g_dssLess.Get(), 0);
        ctx->RSSetState(g_rsCullBack.Get());
    }



    static void DrawTerrain(ID3D11DeviceContext* ctx) {
        if (!g_vbTerrain || !g_ibTerrain || g_terrainIndexCount == 0) return;
        UINT stride = sizeof(float) * 6, offset = 0;
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->IASetInputLayout(g_ilPosNorm.Get());
        ID3D11Buffer* vb = g_vbTerrain.Get();
        ctx->IASetVertexBuffers(0, 1, &vb, &stride, &offset);
        ctx->IASetIndexBuffer(g_ibTerrain.Get(), DXGI_FORMAT_R32_UINT, 0);
        ctx->VSSetShader(g_vsTerrain.Get(), nullptr, 0);
        ctx->PSSetShader(g_psTerrain.Get(), nullptr, 0);
        ctx->VSSetConstantBuffers(0, 1, g_cbVS.GetAddressOf());
        ctx->DrawIndexed(g_terrainIndexCount, 0, 0);
    }

} // namespace simpledx

// ======================= MAIN =======================
int main(int argc, char** argv)
{
    // --- Parse CLI ---
    const char* host = "155.138.129.238";
    uint16_t    port = 10101;
    std::string rpakPath = "rift.assets.rpak";
    std::string sessionGuidStr;

    for (int i = 1; i < argc; ++i) {
        if (std::strncmp(argv[i], "--host=", 7) == 0) host = argv[i] + 7;
        else if (std::strncmp(argv[i], "--port=", 7) == 0) port = (uint16_t)std::atoi(argv[i] + 7);
        else if (std::strncmp(argv[i], "--rpak=", 7) == 0) rpakPath = argv[i] + 7;
        else if (std::strncmp(argv[i], "--session=", 10) == 0) sessionGuidStr = argv[i] + 10;
    }
    if (sessionGuidStr.empty()) { if (const char* s = std::getenv("RIFT_SESSION_GUID")) sessionGuidStr = s; }

    // --- Net boot ---
    RiftNet::Logging::Logger::Init();
    TimerResolutionScope _hires(1);
    NetState net;
    if (!sessionGuidStr.empty()) { net.sessionSid = parseGuidStringToBytes(sessionGuidStr); net.hasSessionSid = true; }
    else spdlog::warn("No --session=GUID provided; server will reject Join until you send a token.");

    RiftClientConfig cfg{}; cfg.event_callback = [](const RiftEvent* ev, void* user) {
        auto* st = static_cast<NetState*>(user); if (!ev || !st) return;
        switch (ev->type) {
        case RIFT_EVENT_CLIENT_CONNECTED:
            RF_NETWORK_INFO("Client connected.");
            st->connected.store(true);
            st->hello_sent = false; st->join_sent = false; st->my_id.store(0);
            st->idle_overlay.store(false); st->reconnect_inflight.store(false);
            st->awaiting_respawn.store(false);
            st->last_packet = st->last_snapshot = st->last_pong = std::chrono::steady_clock::now();
            st->lowSnapAccumS = 0.0; st->reconnect_attempts = 0;
            break;
        case RIFT_EVENT_CLIENT_DISCONNECTED:
            RF_NETWORK_INFO("Client disconnected.");
            st->connected.store(false);
            g_tx.on_disconnect();
            g_rx.stop();
            st->idle_overlay.store(true);
            break;
        case RIFT_EVENT_PACKET_RECEIVED: {
            const RiftPacket& p = ev->data.packet;
            if (p.size && p.data) {
                st->last_packet = std::chrono::steady_clock::now();
                std::lock_guard<std::mutex> lk(st->inbox_mtx);
                st->inbox.emplace_back(p.data, p.data + p.size);
            }
        } break;
        default: break;
        }
        };
    cfg.user_data = &net;
    net.h = rift_client_create(&cfg);
    if (!net.h) { spdlog::critical("rift_client_create failed"); return 10; }
    if (rift_client_connect(net.h, host, port) != RIFT_SUCCESS) { spdlog::critical("connect failed to {}:{}", host, (unsigned)port); return 11; }
    for (int i = 0; i < 200 && !net.connected.load(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    g_tx.start(net.h);

    // Hello + Token
    struct ClientHelloBody { uint16_t proto, caps; uint32_t clientBuild, launcherBuild; } hello{};
    hello.proto = 2; hello.caps = 0; hello.clientBuild = 1021; hello.launcherBuild = 1005;
    SendRawFrame(RWire::Kind::C2S_ClientHello, &hello, sizeof(hello));
    net.hello_sent = true;
    if (net.hasSessionSid) SendSessionToken(net.sessionSid);
    else spdlog::warn("Session token missing; Join will be ignored by server.");

    // --- Window + DX11 renderer (your rr_dx11) ---
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS) != 0) { spdlog::critical("SDL_Init failed: {}", SDL_GetError()); return 12; }
    int width = 1600, height = 900;
    SDL_Window* win = SDL_CreateWindow("RiftForgedClient3D",
        SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, width, height,
        SDL_WINDOW_SHOWN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI);
    if (!win) { spdlog::critical("SDL_CreateWindow failed: {}", SDL_GetError()); return 12; }
    int drawW = width, drawH = height; SDL_GetWindowSize(win, &drawW, &drawH);
    SDL_SysWMinfo wmi; SDL_VERSION(&wmi.version);
    if (!SDL_GetWindowWMInfo(win, &wmi)) { spdlog::critical("SDL_GetWindowWMInfo failed: {}", SDL_GetError()); return 12; }

    rr::RendererDX11 gRenderer;
    {
        rr::InitDX11 initDX{}; initDX.hwnd = wmi.info.win.window; initDX.width = drawW; initDX.height = drawH;
        if (!gRenderer.init(initDX)) { spdlog::critical("RendererDX11 init failed"); return 15; }
    }

    // --- OPEN RPAK & assets ---
    std::unique_ptr<Rpak> gPack;
    try {
        gPack = std::make_unique<Rpak>(rpakPath.c_str());
        std::error_code ec; auto abs = std::filesystem::absolute(rpakPath, ec);
        uintmax_t fsz = std::filesystem::file_size(abs, ec);
        spdlog::info("RPAK opened: {}  ({} bytes)", abs.string(), (unsigned long long)fsz);
    }
    catch (const std::exception& e) { spdlog::critical("Failed to open RPAK '{}': {}", rpakPath.c_str(), e.what()); return 14; }

    // --- Ozz rig + clips ---
    {
        const std::string root = ".";
        std::vector<std::pair<std::string, std::string>> clips = {
            {"A_TPose","Animations/AnimationLibrary_Godot_Standard/clips/A_TPose.ozz"},
            {"Idle",   "Animations/AnimationLibrary_Godot_Standard/clips/Idle.ozz"},
            {"Run",    "Animations/AnimationLibrary_Godot_Standard/clips/Run.ozz"},
            {"Melee",  "Animations/AnimationLibrary_Godot_Standard/clips/Melee_Slash.ozz"},
            {"Bow",    "Animations/AnimationLibrary_Godot_Standard/clips/Bow_Shoot.ozz"},
        };
        if (!gRigPkg.load(root, clips)) spdlog::error("[ozz] rig package load failed (skeleton+clips)");
        const ozz::animation::Animation* idle = gRigPkg.bank.get("Idle") ? gRigPkg.bank.get("Idle") : gRigPkg.bank.get("A_TPose");
        if (idle && !gAnimPlayer.bind(&gRigPkg.rig, idle)) {
            spdlog::warn("[ozz] bind failed (clip duration 0 or bad skeleton)");
            spdlog::info("[ozz] joints={}  Idle? {}  Tpose? {}", gRigPkg.rig.numJoints(),
                gRigPkg.bank.get("Idle") ? "yes" : "no", gRigPkg.bank.get("A_TPose") ? "yes" : "no");
        }
        BuildInvBindFromRest();
        if (gRigPkg.rig.numJoints() > 0) gAnimPlayer.tick(0.f);
    }

    // --- GLB mesh -> your DX11 renderer (RR) ---
    {
        std::filesystem::path exeRoot = std::filesystem::current_path();
        if (!gRenderer.loadGLB(exeRoot / L"Superhuman_Man.glb")) {
            spdlog::critical("loadGLB failed"); return 16;
        }
        // Also load ozz to RR remap
        const std::string root = ".";
        std::vector<std::pair<std::string, std::string>> clips = {
            {"A_TPose","Animations/AnimationLibrary_Godot_Standard/clips/A_TPose.ozz"},
            {"Idle",   "Animations/AnimationLibrary_Godot_Standard/clips/Idle.ozz"},
            {"Run",    "Animations/AnimationLibrary_Godot_Standard/clips/Run.ozz"},
            {"Melee",  "Animations/AnimationLibrary_Godot_Standard/clips/Melee_Slash.ozz"},
            {"Bow",    "Animations/AnimationLibrary_Godot_Standard/clips/Bow_Shoot.ozz"},
        };
        if (!gRenderer.loadOzzRig(root, clips)) { spdlog::critical("loadOzzRig failed"); return 17; }
    }

    // Materials + hero textures
    rr::MaterialCPU mat{};
    {
        std::unordered_map<std::string, rr::MaterialCPU> matLib;
        std::filesystem::path exeRoot = std::filesystem::current_path();
        gRenderer.loadMaterialsV1(exeRoot / L"data\\materials\\materials_v1.json", matLib);
        if (auto it = matLib.find("ELM_CLAY"); it != matLib.end()) mat = it->second;
    }
    rr::TexSet heroTex = gRenderer.loadSuperhumanTextures(std::filesystem::current_path().wstring());

    // Terrain data (loaded, not rendered yet)
    bool flipWinding = false;
    TerrainCfg tcfg = readTerrainCfgFromEnv(argc, argv);
    auto terrainMeshes = loadAllTerrainMeshes(tcfg, flipWinding);
    // Initialize immediate DX11 terrain/sky if rr exposes handles
    {
        rr::DxHandles dxh{};
        if (gRenderer.getDxHandles(dxh)) {
            if (!g_tiles.empty()) simpledx::Init(dxh.dev, g_tiles, tcfg.stride);
            else                  spdlog::warn("[dx] no tiles found; sky only");
        }
        else {
            spdlog::warn("[dx] rr::GetDxHandles not wired yet — terrain/sky pass skipped");
        }
    }

    // --- Main loop ---
    bool running = true; 
    float yaw = 0.0f, pitch = +0.35f, dist = 12.0f;
    bool showGrid = true, showTerrain = true; CullMode cullMode = CullMode::Off; bool prevSpace = false;
    auto last = std::chrono::high_resolution_clock::now();
    auto lastPing = std::chrono::steady_clock::now();
    SDL_SetRelativeMouseMode(SDL_TRUE);

    net.last_input = net.last_packet = net.last_my_seen = std::chrono::steady_clock::now();

    while (running) {
        bool anyInput = false, firedBasic = false, firedHeavy = false;
        SDL_Event e{}; int drawW2 = drawW, drawH2 = drawH;

        while (SDL_PollEvent(&e)) {
            switch (e.type) {
            case SDL_QUIT: GracefulLogout(net); running = false; break;
            case SDL_WINDOWEVENT:
                if (e.window.event == SDL_WINDOWEVENT_SIZE_CHANGED || e.window.event == SDL_WINDOWEVENT_RESIZED) {
                    SDL_GetWindowSize(win, &drawW2, &drawH2);
                    // (Your rr_dx11 renderer already handles resize via gRenderer.resize if you expose it; optional)
                } break;
            case SDL_MOUSEWHEEL: dist -= (float)e.wheel.y * 0.9f; dist = std::clamp(dist, 2.0f, 300.0f); anyInput = true; break;
            case SDL_MOUSEBUTTONDOWN:
                if (e.button.button == SDL_BUTTON_LEFT) { firedBasic = true; anyInput = true; }
                if (e.button.button == SDL_BUTTON_RIGHT) { firedHeavy = true; anyInput = true; }
                break;
            case SDL_MOUSEMOTION:
                yaw += (float)e.motion.xrel * 0.005f;
                pitch += (float)e.motion.yrel * 0.005f;
                pitch = std::clamp(pitch, -1.45f, 1.45f);
                anyInput = true; break;
            case SDL_KEYDOWN:
                anyInput = true;
                switch (e.key.keysym.sym) {
                case SDLK_g: showGrid = !showGrid; break;
                case SDLK_t: showTerrain = !showTerrain; break;
                case SDLK_i:
                {
                    const bool isShift = (e.key.keysym.mod & KMOD_SHIFT) != 0;
                    if (isShift) { g_invSticky = !g_invSticky; if (g_showInv && !g_invSticky) g_invShowUntil = NowS() + 5.0; }
                    else {
                        if (g_showInv) g_showInv = false;
                        else { g_showInv = true; g_invShowUntil = NowS() + 5.0; SendRawFrame(RWire::Kind::C2S_RequestInventory, nullptr, 0); }
                    }
                } break;
                case SDLK_u:
                    cullMode = (cullMode == CullMode::Off ? CullMode::CullCW : (cullMode == CullMode::CullCW ? CullMode::CullCCW : CullMode::Off));
                    break;
                case SDLK_ESCAPE: GracefulLogout(net); running = false; break;
                case SDLK_RETURN:
                    if (!g_shutting_down.load()) {
                        net.idle_overlay.store(true);
                        // quick reconnect
                        {
                            g_tx.stop(); g_rx.stop();
                            if (net.h) { if (net.connected.load()) rift_client_disconnect(net.h); rift_client_destroy(net.h); net.h = nullptr; }
                            net.connected.store(false); net.join_sent = false; net.my_id.store(0); net.ents.clear();
                            RiftClientConfig cfg2{}; cfg2.event_callback = cfg.event_callback; cfg2.user_data = &net;
                            net.h = rift_client_create(&cfg2);
                            if (!net.h || rift_client_connect(net.h, host, port) != RIFT_SUCCESS) {
                                spdlog::critical("reconnect failed"); running = false; break;
                            }
                            for (int i = 0; i < 200 && !net.connected.load(); ++i) { (void)rift_client_poll(net.h, 5); std::this_thread::sleep_for(std::chrono::milliseconds(5)); }
                            g_tx.start(net.h); g_rx.start(net.h);
                            SendRawFrame(RWire::Kind::C2S_ClientHello, &hello, sizeof(hello));
                            if (net.hasSessionSid) SendSessionToken(net.sessionSid);
                            auto t = std::chrono::steady_clock::now();
                            net.last_packet = net.last_snapshot = net.last_pong = t;
                            net.lowSnapAccumS = 0.0; net.awaiting_respawn.store(false); net.idle_overlay.store(true);
                        }
                    }
                    break;
                case SDLK_1: { C2S::UseAbilityMsg u{}; u.client_timestamp_ms = (uint64_t)SDL_GetTicks64(); u.ability_id = 30001; TxPackSend(u, true); } break;
                case SDLK_2: { C2S::UseAbilityMsg u{}; u.client_timestamp_ms = (uint64_t)SDL_GetTicks64(); u.ability_id = 30002; TxPackSend(u, true); } break;
                case SDLK_3: { C2S::UseAbilityMsg u{}; u.client_timestamp_ms = (uint64_t)SDL_GetTicks64(); u.ability_id = 30003; TxPackSend(u, true); } break;
                case SDLK_4: { C2S::UseAbilityMsg u{}; u.client_timestamp_ms = (uint64_t)SDL_GetTicks64(); u.ability_id = 30004; TxPackSend(u, true); } break;
                case SDLK_5: { C2S::UseAbilityMsg u{}; u.client_timestamp_ms = (uint64_t)SDL_GetTicks64(); u.ability_id = 30005; TxPackSend(u, true); } break;
                default: break;
                } break;
            default: break;
            }
        }
        drawW = drawW2; drawH = drawH2;
        if (anyInput) net.last_input = std::chrono::steady_clock::now();

        // Net pump + drain
        (void)rift_client_poll(net.h, 0);
        {
            std::vector<std::vector<uint8_t>> local;
            { std::lock_guard<std::mutex> lk(net.inbox_mtx); local.swap(net.inbox); }
            for (auto& frame : local) {
                auto ph = TryParseHeaderBoth(frame.data(), frame.size()); if (!ph.ok) continue;
                auto kind = (RWire::Kind)ph.kind; const uint8_t* body = frame.data() + ph.body_off; size_t blen = ph.length;
                if (kind == RWire::Kind::S2C_JoinSuccess) {
                    if (blen >= 4) { uint32_t id{}; std::memcpy(&id, body, 4); net.my_id.store(id); net.last_my_seen = std::chrono::steady_clock::now(); }
                }
                else if (kind == RWire::Kind::S2C_Snapshot) {
                    std::unordered_map<uint32_t, MiniT> tmp; if (DecodeSnapshot(body, blen, tmp)) { net.ents.swap(tmp); net.snaps_this_sec.fetch_add(1); net.last_snapshot = std::chrono::steady_clock::now(); }
                }
                else if (kind == RWire::Kind::S2C_Pong) {
                    if (blen >= 16) { uint64_t cts{}; std::memcpy(&cts, body, 8); double now_ms = (double)SDL_GetTicks64(); net.rtt_ms.store(now_ms - (double)cts); }
                    net.last_pong = std::chrono::steady_clock::now();
                }
                else if (kind == (RWire::Kind)0x2810 /* S2C_ProgressHUD */) {
                    const uint8_t* p = body; const uint8_t* e = body + blen;
                    auto ru16 = [&](uint16_t& v)->bool { if (p + 2 > e) return false; v = (uint16_t)p[0] | (uint16_t(p[1]) << 8); p += 2; return true; };
                    uint16_t cl = 0, rl = 0; uint32_t cx = 0, cxMax = 1, rx = 0, rxMax = 1;
                    if (!ru16(cl)) continue; if (p + 4 > e) continue; std::memcpy(&cx, p, 4); p += 4;
                    if (p + 4 > e) continue; std::memcpy(&cxMax, p, 4); p += 4;
                    if (!ru16(rl)) continue; if (p + 4 > e) continue; std::memcpy(&rx, p, 4); p += 4;
                    if (p + 4 > e) continue; std::memcpy(&rxMax, p, 4); p += 4;
                    g_classLevel = cl; g_classXP = cx; g_classXPMax = std::max(1u, cxMax);
                    g_resLevel = rl;   g_resXP = rx;  g_resXPMax = std::max(1u, rxMax);
                    g_hasProgress = true;
                    spdlog::info("[progress] class L{} {}/{} | resonance L{} {}/{}", (unsigned)g_classLevel, g_classXP, g_classXPMax, (unsigned)g_resLevel, g_resXP, g_resXPMax);
                }
                else if (kind == RWire::Kind::S2C_InventorySummary) {
                    const uint8_t* p = body; const uint8_t* e = body + blen;
                    auto rd_u8 = [&](uint8_t& v)->bool { if (p + 1 > e) return false; v = *p++; return true; };
                    auto rd_u32 = [&](uint32_t& v)->bool { if (p + 4 > e) return false; v = rd32(p); p += 4; return true; };
                    auto rd_u64 = [&](uint64_t& v)->bool { if (p + 8 > e) return false; uint64_t x = 0; for (int i = 0; i < 8; i++) x |= uint64_t(p[i]) << (8 * i); p += 8; v = x; return true; };
                    uint32_t activeL = 0, N = 0; uint8_t setB = 0; if (!rd_u32(activeL)) continue; if (!rd_u8(setB)) continue; if (!rd_u32(N)) continue;
                    g_invRows.clear(); g_invRows.reserve(N);
                    for (uint32_t i = 0; i < N; i++) {
                        InventoryRowC r{}; uint8_t where = 0;
                        uint64_t iid = 0; uint32_t defId = 0;
                        if (!rd_u64(iid)) continue; if (!rd_u32(defId)) continue; if (!rd_u8(where)) continue;
                        r.iid = iid; r.defId = defId; r.where = where;
                        if (!rd_u8(r.a)) continue; if (!rd_u8(r.b)) continue; if (!rd_u8(r.c)) continue;
                        g_invRows.push_back(r);
                    }
                    net.activeLoadout = (uint8_t)activeL; net.activeSetB = (setB != 0);
                    if (g_invSticky) g_showInv = true; else if (g_showInv) g_invShowUntil = NowS() + 5.0;
                    g_showInv = true; g_invShowUntil = NowS() + 5.0;
                    spdlog::info("[inv] rows={} L{} {}", (unsigned)g_invRows.size(), (int)net.activeLoadout, net.activeSetB ? "B" : "A");
                }
            }
        }

        // Ping
        if (std::chrono::steady_clock::now() - lastPing > std::chrono::seconds(2)) {
            C2S::PingMsg p{}; p.client_timestamp_ms = (uint64_t)SDL_GetTicks64(); TxPackSend(p, false); lastPing = std::chrono::steady_clock::now();
        }

        // Update tracks + animation
        UpdateTracksForFrame(net.ents);
        auto tnow = std::chrono::high_resolution_clock::now(); float dt = (float)std::chrono::duration<double>(tnow - last).count(); last = tnow;
        gAnimPlayer.tick(dt);

        // --- Camera anchor/orbit ---
// Anchor on head/shoulder; yaw comes from your mouse, but we also
// keep a soft "behind-the-player" shoulder offset.
// --- Camera anchor/orbit ---
        float anchorX = 0.0f, anchorY = 1.8f, anchorZ = 0.0f;

        // If we know our own entity, use that position as target.
        // Otherwise, keep at (0,0) but align Y to the terrain.
        if (uint32_t my = net.my_id.load()) {
            if (auto it = net.ents.find(my); it != net.ents.end()) {
                const MiniT& me = it->second;
                anchorX = me.px;
                anchorZ = me.py; // server uses py as world Z
                // Put the anchor slightly above the ground at that XZ
                float groundY = 0.0f;
                if (SampleTerrainHeight(anchorX, anchorZ, groundY)) {
                    anchorY = groundY + 1.8f; // eye height above terrain
                }
                else {
                    anchorY = me.pz + 0.20f;  // fallback to server Y
                }
            }
        }
        else {
            // No entity yet: use terrain height at origin so we start *above* the mesh
            float groundY = 0.0f;
            if (SampleTerrainHeight(0.0f, 0.0f, groundY)) {
                anchorY = groundY + 1.8f;
            }
        }

        // Nicer defaults (less “nose down” and closer to target)
        dist = std::clamp(dist, 4.0f, 60.0f);     // tighten range a bit
        pitch = std::clamp(pitch, -1.20f, 0.95f);  // keep horizon in frame

        // Spherical orbit around anchor
        const float cy = std::cosf(pitch), sy = std::sinf(pitch);
        const float cx = std::cosf(yaw), sx = std::sinf(yaw);

        // Base orbit eye
        float camX = anchorX + dist * cy * sx;
        float camY = anchorY + dist * sy;
        float camZ = anchorZ + dist * cy * cx;

        // Subtle shoulder offset (over-the-right-shoulder)
        {
            const float shoulder = 0.6f;   // meters to the right
            // Right vector in your XZ plane, derived from yaw
            const float rx = sx;
            const float rz = -cx;
            camX += rx * shoulder;
            camZ += rz * shoulder;
        }

        // Build view/proj (right-handed). rr_dx11 expects column-major CB.
// IMPORTANT: Use VP = P * V, then transpose for column-major storage.
        {
            using namespace DirectX;

            XMVECTOR eye = XMVectorSet(camX, camY, camZ, 1);
            XMVECTOR at = XMVectorSet(anchorX, anchorY, anchorZ, 1);
            XMVECTOR up = XMVectorSet(0, 1, 0, 0);

            // Row-major view/proj
            const XMMATRIX V = XMMatrixLookAtRH(eye, at, up);
            const XMMATRIX P = XMMatrixPerspectiveFovRH(
                XMConvertToRadians(60.0f),
                float(drawW) / float(drawH),
                kCameraNear,             // was 0.1f
                kCameraFar               // was 6000.0f
            );


            // Store row-major for simpledx:
            XMMATRIX VP_row = XMMatrixMultiply(V, P); // V_row * P_row
            XMStoreFloat4x4(&simpledx::g_lastVPRow, VP_row);

            // Store column-major for rr:
            // --- FIX ---
            // Transpose the VP_row matrix (V*P), which results in P_col * V_col
            XMMATRIX VP_cm = XMMatrixTranspose(VP_row);
            // --- END FIX ---
            DirectX::XMFLOAT4X4 VPcm;
            XMStoreFloat4x4(&VPcm, VP_cm);
            gRenderer.setViewProjCM(VPcm);


        }

        // Begin frame (clear)
        float clear[4] = { 0.19f,0.19f,0.19f,1.0f };
        gRenderer.beginFrame(clear);
        // Draw skybox first (behind everything), then terrain
        {
            rr::DxHandles dxh{};
            if (gRenderer.getDxHandles(dxh)) {
                // --- SKY ---
                // Use the row-major VP you stored (g_lastVPRow), and zero the translation in ROW 4.
                DirectX::XMFLOAT4X4 skyVP = simpledx::g_lastVPRow;
                // Remove camera translation *and* fix the homogeneous term.
                skyVP._41 = 0.0f;
                skyVP._42 = 0.0f;
                skyVP._43 = 0.0f;
                skyVP._44 = 1.0f;
                const float SKY_RADIUS = kCameraFar * 0.9f;   // e.g. 5400 if far=6000
                DirectX::XMMATRIX skyModel = DirectX::XMMatrixScaling(SKY_RADIUS, SKY_RADIUS, SKY_RADIUS);
                simpledx::SetMVP(dxh.ctx, skyVP, skyModel);
                simpledx::DrawSky(dxh.ctx);


                // --- TERRAIN ---
                dxh.ctx->RSSetState(simpledx::g_rsCullBackCCW.Get()); // <- this is the important new line
                simpledx::SetMVP(dxh.ctx, simpledx::g_lastVPRow);
                simpledx::DrawTerrain(dxh.ctx);
            }
        }


        // Render entities via your rr::RendererDX11
        for (const auto& kv : net.ents) {
            const uint32_t id = kv.first; const MiniT& t = kv.second;
            if (isProjectileId(id)) {
                // (Optional) draw projectile as small box — omitted for now
                continue;
            }
            // Player model world= S * RY * T
            float S[16], RY[16], Tm[16], M0[16], M[16];
            mtxScale(S, 0.5f, 1.0f, 0.5f);
            mtxRotateY(RY, t.yaw);
            mtxMul(M0, S, RY);
            mtxTranslate(Tm, t.px, t.pz + 1.60f /*feet offset*/, t.py);
            mtxMul(M, M0, Tm);

            using namespace DirectX;
            XMMATRIX world_row = XMLoadFloat4x4(reinterpret_cast<const XMFLOAT4X4*>(M));
            XMMATRIX world_col = XMMatrixTranspose(world_row);

            std::array<float, 16> worldCM;
            XMStoreFloat4x4(reinterpret_cast<XMFLOAT4X4*>(worldCM.data()), world_col);
            gRenderer.drawSkinnedAtWorld(worldCM, mat, heroTex, /*identityGm=*/false);
        }
        if (net.ents.empty()) { // <--- ALSO APPLY THE FIX HERE
            float S[16], RY[16], Tm[16], M0[16], M[16];
            mtxScale(S, 0.5f, 1.0f, 0.5f);
            mtxRotateY(RY, 0.0f);
            mtxMul(M0, S, RY);
            float gY = 0.0f;
            SampleTerrainHeight(0.0f, 0.0f, gY);
            mtxTranslate(Tm, 0.0f, gY + 1.60f, 0.0f);
            mtxMul(M, M0, Tm);

            // --- FIX (for the "no entities" case) ---
            using namespace DirectX;
            XMMATRIX world_row = XMLoadFloat4x4(reinterpret_cast<const XMFLOAT4X4*>(M));
            XMMATRIX world_col = XMMatrixTranspose(world_row);

            std::array<float, 16> worldCM;
            XMStoreFloat4x4(reinterpret_cast<XMFLOAT4X4*>(worldCM.data()), world_col);
            // --- END FIX ---

            gRenderer.drawSkinnedAtWorld(worldCM, mat, heroTex, /*identityGm=*/false);
        }
        // Minimal overlays (stubs)
        DrawHUD_MyBars(net.ents, (uint32_t)net.my_id.load());
        DrawInventoryOverlay((uint16_t)drawW, (uint16_t)drawH, net.activeLoadout, net.activeSetB);
        DrawProgressBarsTopCenter((uint16_t)drawW, (uint16_t)drawH);

        // End frame (present)
        gRenderer.endFrame();

        SDL_Delay(1);
    }

    // Teardown
    SDL_DestroyWindow(win);
    SDL_Quit();

    if (!g_shutting_down.load() && net.h) {
        g_tx.stop();
        rift_client_disconnect(net.h);
        rift_client_destroy(net.h);
    }
    gPack.reset();
    return 0;
}
