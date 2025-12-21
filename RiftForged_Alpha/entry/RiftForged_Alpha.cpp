// File: RiftForgedAlphaClient.cpp
// Single translation unit: NetClient wrapper + DX11 (rr_dx11) + legacy terrain/sky/ui2d pass.
// Drop into your client project and wire to your existing RiftNet + RiftHandler + rr_dx11 libs.

#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS
#endif

#define NOMINMAX
#define SDL_MAIN_HANDLED

#include <sdl2/SDL.h>
#include <sdl2/SDL_syswm.h>

#include <spdlog/spdlog.h>

#include <atomic>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <limits>
#include <mutex>
#include <optional>
#include <regex>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>
#include <algorithm>

// ---- RMath / Renderer ----
#include "include/RMath.hpp"
#include "include/RiftRenderer/rr_dx11.hpp"
#include "include/RiftRenderer/rr_api.hpp"

// ---- RiftNet ----
#include "include/RiftNet/RiftClient.hpp"
#include "utilities/Logger/Logger.hpp"
#include "utilities/TimerResolution/TimerResolution.hpp"

// ---- RiftHandler wire + messages ----
#include "include/c2s_messages/c2s_messages.hpp"
#include "include/s2c_messages/s2c_messages.hpp"
#include "include/net/serialization/rfh_wire_core.hpp"
#include "include/net/rfh_wire_pack.hpp"
#include "include/net/client_shims.hpp"
#include "include/net/Wire_Dispatch_Client.hpp"

// --- DX11 helpers (terrain+sky+ui2d immediate pass) ---
#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "d3dcompiler.lib")
using Microsoft::WRL::ComPtr;

namespace RWire = ::RiftHandler::Wire;
namespace C2S = ::RiftHandler::C2S;
namespace S2C = ::RiftHandler::S2C;

// =======================================================
// Utility
// =======================================================
static inline std::uint64_t NowMs() noexcept {
    using namespace std::chrono;
    return (std::uint64_t)duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

static inline std::array<std::uint8_t, 16> ParseGuidStringToBytes(const std::string& in) {
    auto hex = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        c |= 0x20;
        if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
        return -1;
        };

    std::string s;
    s.reserve(32);
    for (char c : in) {
        if (c == '{' || c == '}' || c == '-' || c == ' ') continue;
        s.push_back(c);
    }
    if (s.size() != 32) return {};

    auto read_u32 = [&](int off) -> std::uint32_t {
        std::uint32_t v = 0;
        for (int i = 0; i < 8; i++) v = (v << 4) | (std::uint32_t)hex(s[off + i]);
        return v;
        };
    auto read_u16 = [&](int off) -> std::uint16_t {
        std::uint16_t v = 0;
        for (int i = 0; i < 4; i++) v = (std::uint16_t)((v << 4) | (std::uint16_t)hex(s[off + i]));
        return v;
        };
    auto read_u8 = [&](int off) -> std::uint8_t {
        return (std::uint8_t)((hex(s[off]) << 4) | hex(s[off + 1]));
        };

    std::uint32_t data1 = read_u32(0);
    std::uint16_t data2 = read_u16(8);
    std::uint16_t data3 = read_u16(12);

    std::uint8_t d4[8];
    for (int i = 0; i < 8; i++) d4[i] = read_u8(16 + 2 * i);

    std::array<std::uint8_t, 16> out{};
    out[0] = (std::uint8_t)(data1 & 0xFF);
    out[1] = (std::uint8_t)((data1 >> 8) & 0xFF);
    out[2] = (std::uint8_t)((data1 >> 16) & 0xFF);
    out[3] = (std::uint8_t)((data1 >> 24) & 0xFF);

    out[4] = (std::uint8_t)(data2 & 0xFF);
    out[5] = (std::uint8_t)((data2 >> 8) & 0xFF);

    out[6] = (std::uint8_t)(data3 & 0xFF);
    out[7] = (std::uint8_t)((data3 >> 8) & 0xFF);

    for (int i = 0; i < 8; i++) out[8 + i] = d4[i];
    return out;
}

// =======================================================
// Column-major matrix helpers (float[16])
// =======================================================
static inline void CM_Identity(float m[16]) {
    std::memset(m, 0, 16 * sizeof(float));
    m[0] = 1; m[5] = 1; m[10] = 1; m[15] = 1;
}

static inline void CM_PerspectiveRH(float out[16], float fovyRad, float aspect, float zn, float zf) {
    CM_Identity(out);
    const float f = 1.0f / std::tan(fovyRad * 0.5f);
    out[0] = f / aspect;
    out[5] = f;
    out[10] = zf / (zn - zf);
    out[11] = -1.0f;
    out[14] = (zn * zf) / (zn - zf);
    out[15] = 0.0f;
}

static inline RMath::RVec3 V3(float x, float y, float z) { return RMath::RVec3{ x,y,z }; }

static inline float Dot3(const RMath::RVec3& a, const RMath::RVec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static inline RMath::RVec3 Cross3(const RMath::RVec3& a, const RMath::RVec3& b) {
    return RMath::RVec3{ a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x };
}
static inline RMath::RVec3 Normalize3(const RMath::RVec3& v) {
    const float l2 = Dot3(v, v);
    if (l2 <= 1e-12f) return RMath::RVec3{ 0,0,0 };
    const float inv = 1.0f / std::sqrt(l2);
    return RMath::RVec3{ v.x * inv, v.y * inv, v.z * inv };
}

static inline void CM_LookAtRH(float out[16], const RMath::RVec3& eye, const RMath::RVec3& at, const RMath::RVec3& up) {
    // Column-major, right-handed
    const RMath::RVec3 f = Normalize3(RMath::RVec3{ eye.x - at.x, eye.y - at.y, eye.z - at.z }); // forward (camera +Z)
    const RMath::RVec3 r = Normalize3(Cross3(up, f));
    const RMath::RVec3 u = Cross3(f, r);

    // Basis in columns
    out[0] = r.x; out[1] = u.x; out[2] = f.x; out[3] = 0.0f;
    out[4] = r.y; out[5] = u.y; out[6] = f.y; out[7] = 0.0f;
    out[8] = r.z; out[9] = u.z; out[10] = f.z; out[11] = 0.0f;

    out[12] = -Dot3(r, eye);
    out[13] = -Dot3(u, eye);
    out[14] = -Dot3(f, eye);
    out[15] = 1.0f;
}

static inline RMath::RMat4 RM_FromF16(const float f[16]) {
    RMath::RMat4 m;
    std::memcpy(m.data(), f, 16 * sizeof(float));
    return m;
}
static inline void RM_ToF16(const RMath::RMat4& m, float out[16]) {
    std::memcpy(out, m.data(), 16 * sizeof(float));
}

static inline float Deg2Rad(float d) { return d * 0.017453292519943295769f; }

// =======================================================
// ui2d (DX11 immediate rectangles) — from your legacy client
// =======================================================
namespace ui2d {
    struct UIVertex { float x, y, z; float r, g, b, a; };
    struct CBMVP { float mvp[16]; };

    static ComPtr<ID3D11VertexShader>  g_vs;
    static ComPtr<ID3D11PixelShader>   g_ps;
    static ComPtr<ID3D11InputLayout>   g_il;
    static ComPtr<ID3D11Buffer>        g_cbMVP;
    static ComPtr<ID3D11Buffer>        g_vb;
    static ComPtr<ID3D11Buffer>        g_ib;

    static ID3D11DeviceContext* g_ctx = nullptr;
    static int g_scrW = 0, g_scrH = 0;

    static const char* VS_SRC = R"(
        cbuffer CBMVP : register(b0) { float4x4 mvp; }
        struct VSIn { float3 pos : POSITION; float4 col : COLOR0; };
        struct VSOut{ float4 sv  : SV_POSITION; float4 col : COLOR0; };
        VSOut main(VSIn i) {
            VSOut o;
            o.sv  = mul(mvp, float4(i.pos, 1));
            o.col = i.col;
            return o;
        }
    )";

    static const char* PS_SRC = R"(
        struct PSIn{ float4 sv  : SV_POSITION; float4 col : COLOR0; };
        float4 main(PSIn i) : SV_Target { return i.col; }
    )";

    static HRESULT Compile(const char* src, const char* entry, const char* target, ComPtr<ID3DBlob>& blob) {
        UINT flags = D3DCOMPILE_ENABLE_STRICTNESS;
#if defined(_DEBUG)
        flags |= D3DCOMPILE_DEBUG | D3DCOMPILE_SKIP_OPTIMIZATION;
#else
        flags |= D3DCOMPILE_OPTIMIZATION_LEVEL3;
#endif
        ComPtr<ID3DBlob> err;
        HRESULT hr = D3DCompile(src, std::strlen(src), nullptr, nullptr, nullptr,
            entry, target, flags, 0, blob.GetAddressOf(), err.GetAddressOf());
        if (FAILED(hr) && err) spdlog::error("ui2d D3DCompile {} {}: {}", entry, target, (const char*)err->GetBufferPointer());
        return hr;
    }

    static void Init(ID3D11Device* dev) {
        if (g_vs) return;

        ComPtr<ID3DBlob> vsb, psb;
        if (FAILED(Compile(VS_SRC, "main", "vs_5_0", vsb))) return;
        if (FAILED(Compile(PS_SRC, "main", "ps_5_0", psb))) return;

        if (FAILED(dev->CreateVertexShader(vsb->GetBufferPointer(), vsb->GetBufferSize(), nullptr, &g_vs))) return;
        if (FAILED(dev->CreatePixelShader(psb->GetBufferPointer(), psb->GetBufferSize(), nullptr, &g_ps))) return;

        D3D11_INPUT_ELEMENT_DESC ild[] = {
            { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT,    0, 0,  D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "COLOR",    0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        };
        if (FAILED(dev->CreateInputLayout(ild, _countof(ild),
            vsb->GetBufferPointer(), vsb->GetBufferSize(),
            &g_il))) return;

        D3D11_BUFFER_DESC cbd{};
        cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        cbd.ByteWidth = sizeof(CBMVP);
        cbd.Usage = D3D11_USAGE_DYNAMIC;
        cbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        dev->CreateBuffer(&cbd, nullptr, &g_cbMVP);

        D3D11_BUFFER_DESC vbd{};
        vbd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        vbd.ByteWidth = sizeof(UIVertex) * 4;
        vbd.Usage = D3D11_USAGE_DYNAMIC;
        vbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        dev->CreateBuffer(&vbd, nullptr, &g_vb);

        D3D11_BUFFER_DESC ibd{};
        ibd.BindFlags = D3D11_BIND_INDEX_BUFFER;
        ibd.ByteWidth = sizeof(uint16_t) * 6;
        ibd.Usage = D3D11_USAGE_IMMUTABLE;
        uint16_t idx[6] = { 0,1,2, 0,2,3 };
        D3D11_SUBRESOURCE_DATA initIdx{ idx, 0, 0 };
        dev->CreateBuffer(&ibd, &initIdx, &g_ib);
    }

    static void SetContext(ID3D11DeviceContext* ctx, int scrW, int scrH) {
        g_ctx = ctx;
        g_scrW = scrW;
        g_scrH = scrH;

        if (!g_ctx || !g_cbMVP) return;

        CBMVP cb{};
        const float L = 0.0f, R = float(scrW);
        const float T = 0.0f, B = float(scrH);
        const float zn = 0.0f, zf = 1.0f;

        float m[16];
        std::memset(m, 0, sizeof(m));
        m[0] = 2.0f / (R - L);
        m[5] = 2.0f / (T - B);
        m[10] = 1.0f / (zf - zn);
        m[12] = -(R + L) / (R - L);
        m[13] = -(T + B) / (T - B);
        m[14] = -zn / (zf - zn);
        m[15] = 1.0f;
        std::memcpy(cb.mvp, m, sizeof(m));

        D3D11_MAPPED_SUBRESOURCE map{};
        if (SUCCEEDED(g_ctx->Map(g_cbMVP.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &map))) {
            std::memcpy(map.pData, &cb, sizeof(cb));
            g_ctx->Unmap(g_cbMVP.Get(), 0);
        }

        D3D11_VIEWPORT vp{};
        vp.TopLeftX = 0.0f;
        vp.TopLeftY = 0.0f;
        vp.Width = float(g_scrW);
        vp.Height = float(g_scrH);
        vp.MinDepth = 0.0f;
        vp.MaxDepth = 1.0f;
        g_ctx->RSSetViewports(1, &vp);
    }

    static void DrawRect(float x, float y, float w, float h, uint32_t rgba) {
        if (!g_ctx || !g_vs || !g_ps || !g_il || !g_vb || !g_ib || !g_cbMVP) return;

        const float r = ((rgba >> 0) & 0xFF) / 255.0f;
        const float g = ((rgba >> 8) & 0xFF) / 255.0f;
        const float b = ((rgba >> 16) & 0xFF) / 255.0f;
        const float a = ((rgba >> 24) & 0xFF) / 255.0f;

        UIVertex verts[4] = {
            { x,     y,     0.0f, r,g,b,a },
            { x + w, y,     0.0f, r,g,b,a },
            { x + w, y + h, 0.0f, r,g,b,a },
            { x,     y + h, 0.0f, r,g,b,a },
        };

        D3D11_MAPPED_SUBRESOURCE map{};
        if (SUCCEEDED(g_ctx->Map(g_vb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &map))) {
            std::memcpy(map.pData, verts, sizeof(verts));
            g_ctx->Unmap(g_vb.Get(), 0);
        }

        UINT stride = sizeof(UIVertex), offset = 0;
        g_ctx->IASetInputLayout(g_il.Get());
        g_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ID3D11Buffer* vb = g_vb.Get();
        g_ctx->IASetVertexBuffers(0, 1, &vb, &stride, &offset);
        g_ctx->IASetIndexBuffer(g_ib.Get(), DXGI_FORMAT_R16_UINT, 0);

        g_ctx->VSSetShader(g_vs.Get(), nullptr, 0);
        g_ctx->PSSetShader(g_ps.Get(), nullptr, 0);
        g_ctx->VSSetConstantBuffers(0, 1, g_cbMVP.GetAddressOf());

        g_ctx->OMSetDepthStencilState(nullptr, 0);
        g_ctx->OMSetBlendState(nullptr, nullptr, 0xffffffff);

        g_ctx->DrawIndexed(6, 0, 0);
    }
} // namespace ui2d

static inline uint32_t RGBA(uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) {
    return (uint32_t(a) << 24) | (uint32_t(b) << 16) | (uint32_t(g) << 8) | uint32_t(r);
}
static inline void DrawRect2D(float x, float y, float w, float h, uint32_t color) { ui2d::DrawRect(x, y, w, h, color); }
static inline void DrawBar2D(float x, float y, float w, float h, float frac, uint32_t back, uint32_t fill) {
    frac = std::clamp(frac, 0.0f, 1.0f);
    DrawRect2D(x, y, w, h, back);
    DrawRect2D(x, y, w * frac, h, fill);
}

// =======================================================
// Terrain loader (RAW32) — loader-only from your legacy client
// =======================================================
struct TileKey { int x{}, y{}; bool operator==(const TileKey& o)const { return x == o.x && y == o.y; } };
struct TileKeyHash { size_t operator()(const TileKey& k) const noexcept { return (size_t(uint32_t(k.x)) << 1) ^ size_t(uint32_t(k.y) * 0x9e3779b1u); } };

struct TerrainCfg {
    std::string root = "Terrains";
    int   res = 4096;
    float mps = 1.0f;
    std::string pattern = "hm_{x}_{y}.raw";
    float heightRange = 1.0f;
    float heightOffset = 0.0f;
    int   stride = 16;
};

static bool try_getenv(const char* name, std::string& out) {
#if defined(_WIN32)
    char* buf = nullptr; size_t len = 0;
    if (_dupenv_s(&buf, &len, name) == 0 && buf) { out.assign(buf); free(buf); return true; }
    return false;
#else
    if (const char* v = std::getenv(name)) { out.assign(v); return true; }
    return false;
#endif
}

static bool g_flipRows = false;

static bool parseXY(const TerrainCfg&, const std::string& stem, int& x, int& y) {
    {
        std::regex re(R"(.*?x(-?\d+)[\-_]?y(-?\d+).*)", std::regex::icase);
        std::smatch m;
        if (std::regex_match(stem, m, re)) { x = std::stoi(m[1]); y = std::stoi(m[2]); return true; }
    }
    {
        std::regex re(R"(.*?(-?\d+)[^0-9]+(-?\d+).*)");
        std::smatch m;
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
    auto repl = [&](const char* key, std::string v) {
        size_t p = s.find(key);
        if (p != std::string::npos) s.replace(p, std::strlen(key), v);
        };
    repl("{x}", std::to_string(x));
    repl("{y}", std::to_string(y));
    return (std::filesystem::path(s)).string();
}

static std::vector<TileKey> scanTiles(const TerrainCfg& cfg) {
    namespace fs = std::filesystem;
    std::vector<TileKey> out;
    std::unordered_set<long long> seen;
    if (!fs::exists(cfg.root)) return out;

    auto make = [&](int x, int y) {
        long long kk = ((long long)x << 32) ^ (unsigned long long)y;
        if (seen.insert(kk).second) out.push_back({ x,y });
        };

    for (auto& e : fs::directory_iterator(cfg.root)) {
        if (!e.is_regular_file()) continue;
        auto p = e.path();
        int x = 0, y = 0;
        if (parseXY(cfg, p.stem().string(), x, y)) make(x, y);
    }

    std::sort(out.begin(), out.end(), [](auto& a, auto& b) { if (a.y != b.y) return a.y < b.y; return a.x < b.x; });
    return out;
}

struct FloatTile {
    int W = 0, H = 0;
    float mps = 1.0f;
    float originX = 0, originY = 0;
    std::vector<float> h;
    float hScale = 1.0f;
    float hOffset = 0.0f;
};

static std::optional<FloatTile> loadRAW32(const TerrainCfg& cfg, const TileKey& k, const std::filesystem::path& file) {
    std::ifstream f(file, std::ios::binary);
    if (!f.good()) return std::nullopt;

    const size_t need = size_t(cfg.res) * size_t(cfg.res) * sizeof(float);
    f.seekg(0, std::ios::end);
    if ((size_t)f.tellg() != need) return std::nullopt;
    f.seekg(0, std::ios::beg);

    FloatTile t;
    t.W = cfg.res; t.H = cfg.res; t.mps = cfg.mps;
    t.h.resize(size_t(t.W) * size_t(t.H));

    if (!f.read(reinterpret_cast<char*>(t.h.data()), need)) return std::nullopt;

    t.originX = float(k.x) * float(t.W) * t.mps;
    t.originY = float(k.y) * float(t.H) * t.mps;

    float rmin = FLT_MAX, rmax = -FLT_MAX;
    for (float v : t.h) { rmin = std::min(rmin, v); rmax = std::max(rmax, v); }
    bool looksNormalized = (rmin >= -0.01f && rmax <= 1.01f);

    t.hScale = looksNormalized ? cfg.heightRange : 1.0f;
    t.hOffset = cfg.heightOffset;

    spdlog::info("[terrain] RAW32 loaded '{}' ({}x{}) raw=[{},{}] scale={} off={}",
        file.string(), t.W, t.H, rmin, rmax, t.hScale, t.hOffset);
    return t;
}

struct LoadedTile { TileKey key; FloatTile tile; };
static std::vector<LoadedTile> g_tiles;

static std::vector<LoadedTile> loadAllTerrainTiles(const TerrainCfg& cfg) {
    using namespace std::filesystem;
    std::vector<LoadedTile> out;
    auto keys = scanTiles(cfg);

    for (const auto& k : keys) {
        path base = path(cfg.root) / fmtPattern(cfg.pattern, k.x, k.y);

        std::optional<FloatTile> ft;
        {
            std::ifstream f(base, std::ios::binary);
            if (f.good()) ft = loadRAW32(cfg, k, base);
        }

        if (!ft) {
            for (auto ext : { ".raw",".r32",".bin" }) {
                path p = base; p += ext;
                std::ifstream f(p, std::ios::binary);
                if (f.good()) { ft = loadRAW32(cfg, k, p); if (ft) break; }
            }
        }

        if (ft) out.push_back({ k, *ft });
        else    spdlog::warn("[terrain] skip tile {},{}", k.x, k.y);
    }

    spdlog::info("[terrain] tiles loaded: {}", out.size());
    return out;
}

// =======================================================
// simpledx (terrain + sky) — immediate pass from your legacy client
// =======================================================
namespace simpledx {

    struct VSConstants { float mvp[16]; };

    static const char* VS_TERRAIN_SRC = R"(
#pragma pack_matrix(column_major)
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
    return float4(0.15, 0.45, 0.18, 1) * l;
}
)";

    static const char* VS_SKY_SRC = R"(
#pragma pack_matrix(column_major)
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
    float3 top = float3(0.06,0.08,0.12);
    float3 mid = float3(0.20,0.28,0.42);
    float3 col = lerp(top, mid, y);
    return float4(col, 1);
}
)";

    static HRESULT Compile(const char* src, const char* entry, const char* target, ComPtr<ID3DBlob>& blob) {
        UINT flags = D3DCOMPILE_ENABLE_STRICTNESS;
#if defined(_DEBUG)
        flags |= D3DCOMPILE_DEBUG | D3DCOMPILE_SKIP_OPTIMIZATION;
#else
        flags |= D3DCOMPILE_OPTIMIZATION_LEVEL3;
#endif
        ComPtr<ID3DBlob> err;
        HRESULT hr = D3DCompile(src, std::strlen(src), nullptr, nullptr, nullptr,
            entry, target, flags, 0, blob.GetAddressOf(), err.GetAddressOf());
        if (FAILED(hr) && err) spdlog::error("D3DCompile {} {}: {}", entry, target, (const char*)err->GetBufferPointer());
        return hr;
    }

    static ComPtr<ID3D11VertexShader>  g_vsTerrain, g_vsSky;
    static ComPtr<ID3D11PixelShader>   g_psTerrain, g_psSky;
    static ComPtr<ID3D11InputLayout>   g_ilPosNorm, g_ilSky;
    static ComPtr<ID3D11Buffer>        g_cbVS;
    static ComPtr<ID3D11Buffer>        g_vbTerrain, g_ibTerrain;
    static UINT                        g_terrainIndexCount = 0;
    static ComPtr<ID3D11Buffer>        g_vbSky;
    static UINT                        g_skyVertCount = 36;
    static bool                        g_ready = false;

    static const float SKY_CUBE_POS[36 * 3] = {
        1,-1,-1, 1, 1,-1, 1, 1, 1,  1,-1,-1, 1, 1, 1, 1,-1, 1,
       -1,-1,-1,-1,-1, 1,-1, 1, 1, -1,-1,-1,-1, 1, 1,-1, 1,-1,
       -1, 1,-1, 1, 1,-1, 1, 1, 1, -1, 1,-1, 1, 1, 1,-1, 1, 1,
       -1,-1,-1,-1,-1, 1, 1,-1, 1, -1,-1,-1, 1,-1, 1, 1,-1,-1,
       -1,-1, 1, 1,-1, 1, 1, 1, 1, -1,-1, 1, 1, 1, 1,-1, 1, 1,
       -1,-1,-1,-1, 1,-1, 1, 1,-1, -1,-1,-1, 1, 1,-1, 1,-1,-1
    };
  

    static HRESULT BuildShaders(ID3D11Device* dev) {
        ComPtr<ID3DBlob> vsTerrBlob, psTerrBlob, vsSkyBlob, psSkyBlob;

        if (FAILED(Compile(VS_TERRAIN_SRC, "main", "vs_5_0", vsTerrBlob))) return E_FAIL;
        if (FAILED(Compile(PS_TERRAIN_SRC, "main", "ps_5_0", psTerrBlob))) return E_FAIL;
        if (FAILED(Compile(VS_SKY_SRC, "main", "vs_5_0", vsSkyBlob)))  return E_FAIL;
        if (FAILED(Compile(PS_SKY_SRC, "main", "ps_5_0", psSkyBlob)))  return E_FAIL;

        if (FAILED(dev->CreateVertexShader(vsTerrBlob->GetBufferPointer(), vsTerrBlob->GetBufferSize(), nullptr, g_vsTerrain.ReleaseAndGetAddressOf()))) return E_FAIL;
        if (FAILED(dev->CreatePixelShader(psTerrBlob->GetBufferPointer(), psTerrBlob->GetBufferSize(), nullptr, g_psTerrain.ReleaseAndGetAddressOf()))) return E_FAIL;
        if (FAILED(dev->CreateVertexShader(vsSkyBlob->GetBufferPointer(), vsSkyBlob->GetBufferSize(), nullptr, g_vsSky.ReleaseAndGetAddressOf())))     return E_FAIL;
        if (FAILED(dev->CreatePixelShader(psSkyBlob->GetBufferPointer(), psSkyBlob->GetBufferSize(), nullptr, g_psSky.ReleaseAndGetAddressOf())))     return E_FAIL;

        D3D11_INPUT_ELEMENT_DESC posnorm[] = {
            {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,0,  D3D11_INPUT_PER_VERTEX_DATA,0},
            {"NORMAL",  0,DXGI_FORMAT_R32G32B32_FLOAT,0,12, D3D11_INPUT_PER_VERTEX_DATA,0}
        };
        if (FAILED(dev->CreateInputLayout(posnorm, 2, vsTerrBlob->GetBufferPointer(), vsTerrBlob->GetBufferSize(), g_ilPosNorm.ReleaseAndGetAddressOf()))) return E_FAIL;

        D3D11_INPUT_ELEMENT_DESC posonly[] = {
            {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,0, D3D11_INPUT_PER_VERTEX_DATA,0}
        };
        if (FAILED(dev->CreateInputLayout(posonly, 1, vsSkyBlob->GetBufferPointer(), vsSkyBlob->GetBufferSize(), g_ilSky.ReleaseAndGetAddressOf()))) return E_FAIL;

        D3D11_BUFFER_DESC cbd{};
        cbd.ByteWidth = sizeof(VSConstants);
        cbd.Usage = D3D11_USAGE_DEFAULT;
        cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        if (FAILED(dev->CreateBuffer(&cbd, nullptr, g_cbVS.ReleaseAndGetAddressOf()))) return E_FAIL;

        return S_OK;
    }

    static void BuildSkyVB(ID3D11Device* dev) {
        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth = sizeof(SKY_CUBE_POS);
        bd.Usage = D3D11_USAGE_DEFAULT;
        bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        D3D11_SUBRESOURCE_DATA init{ (const void*)SKY_CUBE_POS, 0, 0 };
        dev->CreateBuffer(&bd, &init, g_vbSky.ReleaseAndGetAddressOf());
    }

    static void BuildTerrainVBIB(const FloatTile& t, ID3D11Device* dev, int stride) {
        struct V { float x, y, z; float nx, ny, nz; };

        auto H = [&](int x, int z)->float {
            x = std::clamp(x, 0, t.W - 1);
            z = std::clamp(z, 0, t.H - 1);
            int rz = g_flipRows ? (t.H - 1 - z) : z;
            float raw = t.h[(size_t)rz * (size_t)t.W + (size_t)x];
            return t.hOffset + raw * t.hScale;
            };

        const int VX = 1 + (t.W - 1) / stride;
        const int VZ = 1 + (t.H - 1) / stride;

        std::vector<V> verts;
        verts.reserve((size_t)VX * (size_t)VZ);

        const float dx = float(stride) * t.mps;
        const float dz = float(stride) * t.mps;

        for (int j = 0; j < VZ; ++j) {
            int z = j * stride;
            for (int i = 0; i < VX; ++i) {
                int x = i * stride;

                float wx = t.originX + x * t.mps;
                float wz = t.originY + z * t.mps;

                float hC = H(x, z);
                float hL = H(x - stride, z);
                float hR = H(x + stride, z);
                float hD = H(x, z - stride);
                float hU = H(x, z + stride);

                float dhdx = (hR - hL) / (2.0f * dx);
                float dhdz = (hU - hD) / (2.0f * dz);

                float nx = -dhdx, ny = 1.0f, nz = -dhdz;
                float len = std::sqrt(nx * nx + ny * ny + nz * nz);
                if (len > 1e-8f) { nx /= len; ny /= len; nz /= len; }

                verts.push_back({ wx, hC, wz, nx, ny, nz });
            }
        }

        std::vector<uint32_t> idx;
        const int quadsX = VX - 1, quadsZ = VZ - 1;
        idx.reserve((size_t)quadsX * (size_t)quadsZ * 6);

        for (int z = 0; z < quadsZ; ++z) {
            for (int x = 0; x < quadsX; ++x) {
                uint32_t v0 = (uint32_t)(z * VX + x);
                uint32_t v1 = v0 + 1;
                uint32_t v2 = (uint32_t)((z + 1) * VX + x);
                uint32_t v3 = v2 + 1;
                idx.push_back(v0); idx.push_back(v2); idx.push_back(v1);
                idx.push_back(v1); idx.push_back(v2); idx.push_back(v3);
            }
        }

        g_terrainIndexCount = (UINT)idx.size();

        D3D11_BUFFER_DESC vb{};
        vb.ByteWidth = (UINT)(verts.size() * sizeof(V));
        vb.Usage = D3D11_USAGE_DEFAULT;
        vb.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        D3D11_SUBRESOURCE_DATA vinit{ verts.data(), 0, 0 };
        dev->CreateBuffer(&vb, &vinit, g_vbTerrain.ReleaseAndGetAddressOf());

        D3D11_BUFFER_DESC ib{};
        ib.ByteWidth = (UINT)(idx.size() * sizeof(uint32_t));
        ib.Usage = D3D11_USAGE_DEFAULT;
        ib.BindFlags = D3D11_BIND_INDEX_BUFFER;
        D3D11_SUBRESOURCE_DATA iinit{ idx.data(), 0, 0 };
        dev->CreateBuffer(&ib, &iinit, g_ibTerrain.ReleaseAndGetAddressOf());
    }

    static void SetMVP(ID3D11DeviceContext* ctx, const RMath::RMat4& vpCM, const RMath::RMat4& modelCM = RMath::RMat4::Identity()) {
        VSConstants cb{};
        const RMath::RMat4 mvp = vpCM * modelCM;
        RM_ToF16(mvp, cb.mvp);
        ctx->UpdateSubresource(g_cbVS.Get(), 0, nullptr, &cb, 0, 0);
    }

    static void DrawSky(ID3D11DeviceContext* ctx) {
        if (!g_vbSky) return;
        UINT stride = sizeof(float) * 3, offset = 0;
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->IASetInputLayout(g_ilSky.Get());
        ID3D11Buffer* vb = g_vbSky.Get();
        ctx->IASetVertexBuffers(0, 1, &vb, &stride, &offset);
        ctx->VSSetShader(g_vsSky.Get(), nullptr, 0);
        ctx->PSSetShader(g_psSky.Get(), nullptr, 0);
        ctx->VSSetConstantBuffers(0, 1, g_cbVS.GetAddressOf());
        ctx->Draw(g_skyVertCount, 0);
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

    static void Init(ID3D11Device* dev, const std::vector<LoadedTile>& tiles, int stride) {
        if (g_ready) return;
        if (FAILED(BuildShaders(dev))) { spdlog::error("[simpledx] BuildShaders failed"); return; }
        if (!tiles.empty()) BuildTerrainVBIB(tiles.front().tile, dev, stride);
        BuildSkyVB(dev);
        g_ready = true;
        spdlog::info("[simpledx] ready");
    }

} // namespace simpledx

// =======================================================
// Legacy fast snapshot decode helpers (kept for immediate compatibility)
// =======================================================
static inline uint16_t rd16(const uint8_t* p) { return uint16_t(p[0]) | (uint16_t(p[1]) << 8); }
static inline uint32_t rd32(const uint8_t* p) { return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24); }
static inline uint16_t le16(const uint8_t* p) { return rd16(p); }
static inline uint32_t le32(const uint8_t* p) { return rd32(p); }
template<class T, class ClearT>
static void RR_BeginFrame(T& r, const ClearT& clear) {
    if constexpr (requires(T & obj, const ClearT & c) { obj.beginFrame(c); }) r.beginFrame(clear);
    else if constexpr (requires(T & obj, const ClearT & c) { obj.BeginFrame(c); }) r.BeginFrame(clear);
    else RR_BeginFrame(r);
}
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

struct MiniT { float px{}, py{}, pz{}, yaw{}; uint8_t hp{}, will{}; };

static bool DecodeSnapshotFast(const uint8_t* body, size_t blen, std::unordered_map<uint32_t, MiniT>& out) {
    // Matches your legacy fast-path:
    // [0..15]=reserved/hash/tick/etc, [16..17]=count (LE), [18..]=count * 22 bytes
    if (blen < 18) return false;
    const uint16_t count = le16(body + 16);
    const size_t need = 18u + size_t(count) * 22u;
    if (blen < need) return false;

    out.clear();
    const uint8_t* p = body + 18;
    for (uint16_t i = 0; i < count; ++i, p += 22) {
        uint32_t id; float px, py, pz, yaw;
        const uint16_t anim16 = le16(p + 20);
        std::memcpy(&id, p + 0, 4);
        std::memcpy(&px, p + 4, 4);
        std::memcpy(&py, p + 8, 4);
        std::memcpy(&pz, p + 12, 4);
        std::memcpy(&yaw, p + 16, 4);
        const uint8_t hp8 = uint8_t((anim16 >> 8) & 0xFF);
        const uint8_t will8 = uint8_t(anim16 & 0xFF);
        out[id] = MiniT{ px,py,pz,yaw, hp8, will8 };
    }
    return true;
}

// =======================================================
// NetClient wrapper (your header, moved into this .cpp)
// Adds a raw hook so legacy fast-path parsing can coexist with RFH DispatchAll.
// =======================================================
namespace RiftForgedAlpha {

    struct ClientHelloBody {
        std::uint16_t proto{ 2 };
        std::uint16_t caps{ 0 };
        std::uint32_t clientBuild{ 0 };
        std::uint32_t launcherBuild{ 0 };
    };

    struct ClientConfig {
        std::string host{ "127.0.0.1" };
        std::uint16_t port{ 10101 };

        std::array<std::uint8_t, 16> sessionSid{};
        bool hasSessionSid{ false };

        ClientHelloBody hello{};

        bool use_background_poll{ true };
        bool use_tx_thread{ true };

        std::uint32_t connect_timeout_ms{ 1500 };
    };

    class NetClient final {
    public:
        using RawHookFn = void(*)(void* user, const std::uint8_t* bytes, size_t len);

        explicit NetClient(::RiftClientDispatch::IHandlers& handlers)
            : handlers_(handlers) {
        }

        ~NetClient() { Disconnect(); }

        NetClient(const NetClient&) = delete;
        NetClient& operator=(const NetClient&) = delete;

        void SetRawHook(RawHookFn fn, void* user) {
            raw_hook_ = fn;
            raw_hook_user_ = user;
        }

        bool Connect(const ClientConfig& cfg) {
            Disconnect();
            cfg_ = cfg;

            ::RiftClientConfig ncfg{};
            ncfg.event_callback = &NetClient::EventThunk;
            ncfg.user_data = this;

            h_ = ::rift_client_create(&ncfg);
            if (!h_) return false;

            if (::rift_client_connect(h_, cfg_.host.c_str(), cfg_.port) != RIFT_SUCCESS) {
                ::rift_client_destroy(h_);
                h_ = nullptr;
                return false;
            }

            if (cfg_.use_background_poll) startPollThread_();

            const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(cfg_.connect_timeout_ms);
            while (!connected_.load(std::memory_order_acquire) && std::chrono::steady_clock::now() < deadline) {
                if (!cfg_.use_background_poll) (void)::rift_client_poll(h_, 1);
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }

            if (!connected_.load(std::memory_order_acquire)) {
                Disconnect();
                return false;
            }

            if (cfg_.use_tx_thread) startTxThread_();

            SendJoinRequest_();
            //if (cfg_.hasSessionSid) SendSessionToken(cfg_.sessionSid);

            return true;
        }

        void Disconnect() {
            stopTxThread_();
            stopPollThread_();

            {
                std::lock_guard<std::mutex> lk(inbox_mtx_);
                inbox_.clear();
            }

            connected_.store(false, std::memory_order_release);

            if (h_) {
                ::rift_client_disconnect(h_);
                for (int i = 0; i < 10; ++i) (void)::rift_client_poll(h_, 5);
                ::rift_client_destroy(h_);
                h_ = nullptr;
            }
        }

        bool IsConnected() const noexcept { return connected_.load(std::memory_order_acquire); }

        void DispatchInbox() {
            std::vector<std::vector<std::uint8_t>> local;
            {
                std::lock_guard<std::mutex> lk(inbox_mtx_);
                if (inbox_.empty()) return;
                local.swap(inbox_);
            }

            for (auto& pkt : local) {
                if (pkt.empty()) continue;

                if (raw_hook_) raw_hook_(raw_hook_user_, pkt.data(), pkt.size());

                (void)::RiftClientDispatch::DispatchAll(handlers_, pkt.data(), pkt.size());
            }
        }

        void PollOnce(std::uint32_t ms = 1) {
            if (!h_) return;
            (void)::rift_client_poll(h_, ms);
        }

        void SendJoinRequest_() {
            C2S::C2S_JoinRequestMsg join{};
            join.client_timestamp_ms = (uint64_t)SDL_GetTicks64();

            // Fill any required fields here (character id, username, etc.)
            // join.character_guid = ...;
            // join.username = ...;

            Send(join, true);
        }


        //void SendSessionToken(const std::array<std::uint8_t, 16>& sid) {
        //    SendRawFrame(RWire::Kind::C2S_SessionToken, sid.data(), 16u, true);
        //}

        void SendRawFrame(RWire::Kind kind, const void* body, std::uint32_t blen, bool priority) {
            std::vector<std::uint8_t> out;
            out.reserve((size_t)RWire::kHeaderLenOffset + (size_t)blen);

            RWire::Header hdr{ (std::uint16_t)kind, RWire::kVersion, blen };
            RWire::PackHeader(out, hdr);

            if (blen && body) {
                const auto* p = static_cast<const std::uint8_t*>(body);
                out.insert(out.end(), p, p + blen);
            }

            enqueueSend_(std::move(out), priority);
        }

        template<class Msg>
        void Send(const Msg& m, bool priority = false) {
            std::vector<std::uint8_t> frame = ::RiftHandler::Pack(m);
            enqueueSend_(std::move(frame), priority);
        }

    private:
        static void EventThunk(const ::RiftEvent* ev, void* user) {
            auto* self = static_cast<NetClient*>(user);
            if (!self) return;
            self->OnEvent_(ev);
        }

        void OnEvent_(const ::RiftEvent* ev) {
            if (!ev) return;

            switch (ev->type) {
            case RIFT_EVENT_CLIENT_CONNECTED:
                connected_.store(true, std::memory_order_release);
                break;

            case RIFT_EVENT_CLIENT_DISCONNECTED:
                connected_.store(false, std::memory_order_release);
                {
                    std::lock_guard<std::mutex> lk(inbox_mtx_);
                    inbox_.clear();
                }
                break;

            case RIFT_EVENT_PACKET_RECEIVED: {
                const ::RiftPacket& p = ev->data.packet;
                if (!p.data || p.size == 0) break;
                std::lock_guard<std::mutex> lk(inbox_mtx_);
                inbox_.emplace_back(p.data, p.data + p.size);
            } break;

            default:
                break;
            }
        }

        struct TxItem { std::vector<std::uint8_t> bytes; bool priority{ false }; };

        void enqueueSend_(std::vector<std::uint8_t>&& bytes, bool priority) {
            if (!h_) return;

            if (!cfg_.use_tx_thread) {
                ::rift_client_send(h_, bytes.data(), (std::uint32_t)bytes.size());
                return;
            }

            {
                std::lock_guard<std::mutex> lk(tx_mtx_);
                if (tx_q_.size() >= kMaxTxQ) {
                    auto it = std::find_if(tx_q_.begin(), tx_q_.end(), [](const TxItem& i) { return !i.priority; });
                    if (it != tx_q_.end()) tx_q_.erase(it);
                    else return;
                }
                tx_q_.push_back(TxItem{ std::move(bytes), priority });
            }
            tx_cv_.notify_one();
        }

        void startTxThread_() {
            tx_running_.store(true, std::memory_order_release);
            tx_thread_ = std::jthread([this](std::stop_token st) {
                while (!st.stop_requested() && tx_running_.load(std::memory_order_acquire)) {
                    TxItem item;
                    {
                        std::unique_lock<std::mutex> lk(tx_mtx_);
                        tx_cv_.wait(lk, [&] {
                            return st.stop_requested()
                                || !tx_running_.load(std::memory_order_acquire)
                                || !tx_q_.empty();
                            });
                        if (st.stop_requested() || !tx_running_.load(std::memory_order_acquire)) break;
                        item = std::move(tx_q_.front());
                        tx_q_.pop_front();
                    }
                    if (h_ && !item.bytes.empty()) {
                        ::rift_client_send(h_, item.bytes.data(), (std::uint32_t)item.bytes.size());
                    }
                }
                });
        }

        void stopTxThread_() {
            tx_running_.store(false, std::memory_order_release);
            tx_cv_.notify_all();
            if (tx_thread_.joinable()) tx_thread_.request_stop();
            {
                std::lock_guard<std::mutex> lk(tx_mtx_);
                tx_q_.clear();
            }
        }

        void startPollThread_() {
            poll_running_.store(true, std::memory_order_release);
            poll_thread_ = std::jthread([this](std::stop_token st) {
                while (!st.stop_requested() && poll_running_.load(std::memory_order_acquire)) {
                    if (h_) (void)::rift_client_poll(h_, 1);
                    std::this_thread::sleep_for(std::chrono::milliseconds(0));
                }
                });
        }

        void stopPollThread_() {
            poll_running_.store(false, std::memory_order_release);
            if (poll_thread_.joinable()) poll_thread_.request_stop();
        }

    private:
        static constexpr size_t kMaxTxQ = 256;

        ::RiftClientDispatch::IHandlers& handlers_;
        ClientConfig cfg_{};

        ::RiftClientHandle h_{ nullptr };
        std::atomic<bool> connected_{ false };

        RawHookFn raw_hook_{ nullptr };
        void* raw_hook_user_{ nullptr };

        std::mutex inbox_mtx_;
        std::vector<std::vector<std::uint8_t>> inbox_;

        std::atomic<bool> tx_running_{ false };
        std::jthread tx_thread_;
        std::mutex tx_mtx_;
        std::condition_variable tx_cv_;
        std::deque<TxItem> tx_q_;

        std::atomic<bool> poll_running_{ false };
        std::jthread poll_thread_;
    };

} // namespace RiftForgedAlpha

// =======================================================
// Minimal runtime HUD state
// =======================================================
static std::atomic<bool> g_shutting_down{ false };

static bool     g_hasProgress = false;
static uint16_t g_resLevel = 1; static uint32_t g_resXP = 0, g_resXPMax = 1;
static uint16_t g_classLevel = 1; static uint32_t g_classXP = 0, g_classXPMax = 1;

static void DrawProgressBarsTopCenter(uint16_t scrW, uint16_t scrH) {
    (void)scrH;
    if (!g_hasProgress) return;

    const float panelW = 520.0f;
    const float barH = 14.0f;
    const float gap = 8.0f;
    const float y0 = 8.0f;
    const float x = (scrW - panelW) * 0.5f;

    auto drawBar = [&](float y, uint32_t back, uint32_t fill, uint32_t cur, uint32_t max) {
        float pct = (max ? float(cur) / float(max) : 0.0f);
        pct = std::clamp(pct, 0.0f, 1.0f);
        DrawRect2D(x, y, panelW, barH, back);
        DrawRect2D(x, y, panelW * pct, barH, fill);
        };

    const uint32_t back = RGBA(18, 18, 18, 210);
    const uint32_t resFg = RGBA(70, 150, 255, 230);
    const uint32_t clsFg = RGBA(220, 180, 60, 230);

    const float resY = y0 + 12.0f;
    const float clsY = resY + barH + gap;

    drawBar(resY, back, resFg, g_resXP, g_resXPMax);
    drawBar(clsY, back, clsFg, g_classXP, g_classXPMax);
}

static void DrawHUD_MyBars(const std::unordered_map<uint32_t, MiniT>& ents, uint32_t myId, uint16_t scrW, uint16_t scrH) {
    (void)scrH;
    auto it = ents.find(myId);
    if (it == ents.end()) return;

    const MiniT& me = it->second;
    const float hpFrac = float(me.hp) / 255.0f;
    const float willFrac = float(me.will) / 255.0f;

    const float bw = 220.0f, bh = 12.0f, gap = 6.0f, margin = 20.0f;
    const float x0 = float(scrW) - margin - bw;
    const float y0 = float(margin);

    const uint32_t back = RGBA(28, 28, 28, 215);
    const uint32_t hpFg = RGBA(220, 60, 60, 245);
    const uint32_t mpFg = RGBA(70, 150, 255, 245);

    DrawBar2D(x0, y0, bw, bh, hpFrac, back, hpFg);
    DrawBar2D(x0, y0 + bh + gap, bw, bh, willFrac, back, mpFg);
}

// =======================================================
// Input / rate limiting (kept minimal)
// =======================================================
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

struct ClientRuntime {
    std::unordered_map<uint32_t, MiniT> ents;
    std::atomic<uint64_t> my_id{ 0 };
    uint32_t input_seq{ 0 };

    TokenBucket moveLimiter{ 30.0, 8.0, 1.0 };
    TokenBucket turnLimiter{ 90.0, 12.0, 1.0 };
    TokenBucket actionLimiter{ 15.0, 6.0, 1.0 };
};

static inline void ComputeAimXYFromAngles(float yaw, float, float& outAx, float& outAy) {
    outAx = -std::sinf(yaw);
    outAy = -std::cosf(yaw);
    const float len = std::sqrt(outAx * outAx + outAy * outAy);
    if (len > 1e-4f) { outAx /= len; outAy /= len; }
    else { outAx = 0.0f; outAy = -1.0f; }
}

static void SendMovementRawWithFlags(RiftForgedAlpha::NetClient& net, ClientRuntime& st,
    float strafe, float forward, float aimX, float aimY, bool sprint)
{
    if (!st.moveLimiter.consume()) return;

    std::vector<uint8_t> body;
    body.reserve(41);

    auto put_u8 = [&](uint8_t v) { body.push_back(v); };
    auto put_u32 = [&](uint32_t v) { for (int i = 0; i < 4; ++i) put_u8(uint8_t((v >> (8 * i)) & 0xFF)); };
    auto put_u64 = [&](uint64_t v) { for (int i = 0; i < 8; ++i) put_u8(uint8_t((v >> (8 * i)) & 0xFF)); };
    auto put_f32 = [&](float f) { uint32_t u; std::memcpy(&u, &f, 4); put_u32(u); };

    const uint64_t nowMs = (uint64_t)SDL_GetTicks64();
    put_u64(nowMs);
    put_u32(++st.input_seq);

    put_f32(-strafe); put_f32(forward); put_f32(0.0f);
    put_f32(aimX); put_f32(aimY); put_f32(0.0f);

    put_u32(0u);

    static constexpr uint8_t MF_SPRINT = 0x01;
    if (sprint) put_u8(MF_SPRINT);

    net.SendRawFrame(RWire::Kind::C2S_MovementInput, body.data(), (uint32_t)body.size(), false);
}

static void SendBasicAttack(RiftForgedAlpha::NetClient& net, ClientRuntime& st) {
    if (!st.actionLimiter.consume()) return;
    C2S::C2S_BasicAttackIntentMsg a{};
    a.client_timestamp_ms = (uint64_t)SDL_GetTicks64();
    net.Send(a, true);
}

// =======================================================
// Raw packet hook: keep legacy fast snapshot compatible while you transition.
// You can delete this once S2C snapshot is fully handled via DispatchAll.
// =======================================================
struct RawHookCtx {
    ClientRuntime* rt{};
};

static void OnRawPacket(void* user, const uint8_t* bytes, size_t len) {
    auto* ctx = static_cast<RawHookCtx*>(user);
    if (!ctx || !ctx->rt || !bytes || len < 8) return;

    const ParsedHeader ph = TryParseHeaderBoth(bytes, len);
    if (!ph.ok) return;

    const uint8_t* body = bytes + ph.body_off;
    const size_t blen = (size_t)ph.length;

    // If your server still emits the legacy fast snapshot payload, keep this switch.
    // Adjust enum name if yours differs (e.g. S2C_Snapshot vs S2C_SnapshotFast).
    if (ph.kind == (uint16_t)RWire::Kind::S2C_Snapshot) {
        (void)DecodeSnapshotFast(body, blen, ctx->rt->ents);
    }
    // If you have a dedicated fast kind, add it here:
    // else if (ph.kind == (uint16_t)RWire::Kind::S2C_SnapshotFast) { ... }
}

// =======================================================
// Renderer begin/end adapters (safe if rr::RendererDX11 API changes)
// =======================================================
template<class T>
static void RR_TryResize(T& r, int w, int h) {
    if constexpr (requires(T & obj, int W, int H) { obj.resize(W, H); }) r.resize(w, h);
    else if constexpr (requires(T & obj, int W, int H) { obj.onResize(W, H); }) r.onResize(w, h);
    else if constexpr (requires(T & obj, int W, int H) { obj.Resize(W, H); }) r.Resize(w, h);
    else (void)r, (void)w, (void)h;
}

template<class T>
static void RR_BeginFrame(T& r) {
    if constexpr (requires(T & obj) { obj.beginFrame(); }) r.beginFrame();
    else if constexpr (requires(T & obj) { obj.BeginFrame(); }) r.BeginFrame();
    else if constexpr (requires(T & obj) { obj.begin(); }) r.begin();
    else (void)r;
}

template<class T>
static void RR_EndFrame(T& r) {
    if constexpr (requires(T & obj) { obj.endFrame(); }) r.endFrame();
    else if constexpr (requires(T & obj) { obj.EndFrame(); }) r.EndFrame();
    else if constexpr (requires(T & obj) { obj.end(); }) r.end();
    else (void)r;
}

template<class T>
static void RR_Present(T& r) {
    if constexpr (requires(T & obj) { obj.present(); }) r.present();
    else if constexpr (requires(T & obj) { obj.Present(); }) r.Present();
    else (void)r;
}

namespace RiftClientDispatch {

    struct NoopHandlers : IHandlers
    {
        void On(const RiftHandler::S2C::S2C_Pong& m) override { (void)m; }
        void On(const RiftHandler::S2C::S2C_JoinSuccess& m) override { (void)m; }
        void On(const RiftHandler::S2C::S2C_JoinFailed& m) override { (void)m; }
        void On(const RiftHandler::S2C::S2C_ResourceUpdate& m) override { (void)m; }
        void On(const RiftHandler::S2C::S2C_ActionAccepted& m) override { (void)m; }
        void On(const RiftHandler::S2C::S2C_ActionFailed& m) override { (void)m; }
        void On(const RiftHandler::S2C::SnapshotMsg& m) override { (void)m; }
        void On(const RiftHandler::S2C::S2C_RiftStep& m) override { (void)m; }
        void On(const RiftHandler::S2C::S2C_SpawnEffect& m) override { (void)m; }

        void On(const RiftHandler::S2C::S2C_InventorySummary& m) override { (void)m; }
        void On(const RiftHandler::S2C::S2C_ActiveSetChanged& m) override { (void)m; }
        void On(const RiftHandler::S2C::S2C_InventoryGridResized& m) override { (void)m; }
        void On(const RiftHandler::S2C::S2C_InventoryDelta& m) override { (void)m; }

        void On(const RiftHandler::S2C::TreeVM& m) override { (void)m; }
        void On(const RiftHandler::S2C::RankResult& m) override { (void)m; }
        void On(const RiftHandler::S2C::S2C_LoginResult& m) override { (void)m; }
        void On(const RiftHandler::S2C::S2C_UpdateDirective& m) override { (void)m; }
        void On(const RiftHandler::S2C::S2C_ChatMessage& m) override { (void)m; }
        void On(const RiftHandler::S2C::S2C_NameplateUpdate& m) override { (void)m; }

        void On(const RiftHandler::S2C::S2C_NPCQuestGiver& m) override { (void)m; }
        void On(const RiftHandler::S2C::S2C_NPCInteract& m) override { (void)m; }
        void On(const RiftHandler::S2C::S2C_EnvironmentInteract& m) override { (void)m; }

        void On(const RiftHandler::S2C::S2C_LootUpdate& m) override { (void)m; }
        void On(const RiftHandler::S2C::S2C_TradeUpdate& m) override { (void)m; }
        void On(const RiftHandler::S2C::S2C_QuestUpdate& m) override { (void)m; }
    };

} // namespace RiftClientDispatch

// =======================================================
// MAIN
// =======================================================
int main(int argc, char** argv) {
    // --- Parse CLI ---
    const char* host = "127.0.0.1";
    uint16_t    port = 10102;
    std::string sessionGuidStr;

    for (int i = 1; i < argc; ++i) {
        if (std::strncmp(argv[i], "--host=", 7) == 0) host = argv[i] + 7;
        else if (std::strncmp(argv[i], "--port=", 7) == 0) port = (uint16_t)std::atoi(argv[i] + 7);
        else if (std::strncmp(argv[i], "--session=", 10) == 0) sessionGuidStr = argv[i] + 10;
        else if (std::strncmp(argv[i], "--fliprows", 10) == 0) g_flipRows = true;
    }
    if (sessionGuidStr.empty()) {
        if (const char* s = std::getenv("RIFT_SESSION_GUID")) sessionGuidStr = s;
    }

    // --- Net boot ---
    RiftNet::Logging::Logger::Init();
    TimerResolutionScope _hires(1);

    // If IHandlers is a concrete base with default no-ops (expected in your generator),
    // this compiles. If it’s abstract, use your existing client handler implementation here.
    RiftClientDispatch::NoopHandlers handlers{};
    RiftForgedAlpha::NetClient net(handlers);

    RiftForgedAlpha::ClientConfig ncfg{};
    ncfg.host = host;
    ncfg.port = port;
    ncfg.hello.proto = 2;
    ncfg.hello.caps = 0;
    ncfg.hello.clientBuild = 1021;
    ncfg.hello.launcherBuild = 1005;

    if (!sessionGuidStr.empty()) {
        ncfg.sessionSid = ParseGuidStringToBytes(sessionGuidStr);
        ncfg.hasSessionSid = true;
    }
    else {
        spdlog::warn("No --session=GUID provided; server may reject Join until you send a token.");
    }

    // --- SDL window ---
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS) != 0) {
        spdlog::critical("SDL_Init failed: {}", SDL_GetError());
        return 12;
    }

    int width = 1600, height = 900;
    SDL_Window* win = SDL_CreateWindow("RiftForgedAlphaClient",
        SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, width, height,
        SDL_WINDOW_SHOWN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI);
    if (!win) {
        spdlog::critical("SDL_CreateWindow failed: {}", SDL_GetError());
        return 12;
    }

    int drawW = width, drawH = height;
    SDL_GetWindowSize(win, &drawW, &drawH);

    SDL_SysWMinfo wmi; SDL_VERSION(&wmi.version);
    if (!SDL_GetWindowWMInfo(win, &wmi)) {
        spdlog::critical("SDL_GetWindowWMInfo failed: {}", SDL_GetError());
        return 12;
    }

    // --- rr::RendererDX11 init ---
    rr::RendererDX11 gRenderer;
    {
        rr::InitDX11 initDX{};
        initDX.hwnd = wmi.info.win.window;
        initDX.width = drawW;
        initDX.height = drawH;
        if (!gRenderer.init(initDX)) {
            spdlog::critical("RendererDX11 init failed");
            return 15;
        }
    }

    // --- Terrain load + simpledx init ---
    TerrainCfg tcfg = readTerrainCfgFromEnv(argc, argv);
    g_tiles = loadAllTerrainTiles(tcfg);

    {
        rr::DxHandles dxh{};
        if (gRenderer.getDxHandles(dxh)) {
            if (!g_tiles.empty()) simpledx::Init(dxh.dev, g_tiles, tcfg.stride);
            ui2d::Init(dxh.dev);
        }
        else {
            spdlog::warn("[dx] rr::getDxHandles failed; skipping simpledx/ui2d init");
        }
    }

    // --- Connect net ---
    ClientRuntime rt{};
    RawHookCtx rawHook{ &rt };
    net.SetRawHook(&OnRawPacket, &rawHook);

    if (!net.Connect(ncfg)) {
        spdlog::critical("Net connect failed to {}:{}", host, (unsigned)port);
        return 11;
    }
    spdlog::info("Connected to {}:{}", host, (unsigned)port);

    // Optional: auto-send Join if you have that message (adjust struct name if needed).
    // If your server gates everything behind Join, you want this.
    // C2S::C2S_JoinRequestMsg join{};
    // join.client_timestamp_ms = (uint64_t)SDL_GetTicks64();
    // net.Send(join, true);

    // --- Main loop ---
    SDL_SetRelativeMouseMode(SDL_TRUE);

    bool running = true;
    bool resized = false;

    float camYaw = 0.0f;
    float camPitch = +0.35f;
    float camDist = 12.0f;

    auto lastFrame = std::chrono::steady_clock::now();

    while (running) {
        SDL_Event e{};
        resized = false;
        int newW = drawW, newH = drawH;

        while (SDL_PollEvent(&e)) {
            switch (e.type) {
            case SDL_QUIT:
                running = false;
                break;

            case SDL_WINDOWEVENT:
                if (e.window.event == SDL_WINDOWEVENT_SIZE_CHANGED || e.window.event == SDL_WINDOWEVENT_RESIZED) {
                    SDL_GetWindowSize(win, &newW, &newH);
                    resized = true;
                }
                break;

            case SDL_MOUSEWHEEL:
                camDist -= (float)e.wheel.y * 0.9f;
                camDist = std::clamp(camDist, 2.0f, 300.0f);
                break;

            case SDL_MOUSEMOTION:
                camYaw += (float)e.motion.xrel * 0.005f;
                camPitch += (float)e.motion.yrel * 0.005f;
                camPitch = std::clamp(camPitch, -1.45f, 1.45f);
                break;

            case SDL_MOUSEBUTTONDOWN:
                if (e.button.button == SDL_BUTTON_LEFT) {
                    SendBasicAttack(net, rt);
                }
                break;

            case SDL_KEYDOWN:
                if (e.key.keysym.sym == SDLK_ESCAPE) running = false;
                break;

            default:
                break;
            }
        }

        if (resized && newW > 0 && newH > 0) {
            drawW = newW; drawH = newH;
            RR_TryResize(gRenderer, drawW, drawH);
        }

        // --- Network: drain + dispatch ---
        net.DispatchInbox();

        // --- Movement input (WASD) ---
        const Uint8* keys = SDL_GetKeyboardState(nullptr);
        const bool w = keys[SDL_SCANCODE_W] != 0;
        const bool a = keys[SDL_SCANCODE_A] != 0;
        const bool s = keys[SDL_SCANCODE_S] != 0;
        const bool d = keys[SDL_SCANCODE_D] != 0;
        const bool sprint = keys[SDL_SCANCODE_LSHIFT] != 0;

        float forward = float((w ? 1 : 0) - (s ? 1 : 0));
        float strafe = float((d ? 1 : 0) - (a ? 1 : 0));

        float aimX = 0.0f, aimY = -1.0f;
        ComputeAimXYFromAngles(camYaw, camPitch, aimX, aimY);

        if (forward != 0.0f || strafe != 0.0f) {
            SendMovementRawWithFlags(net, rt, strafe, forward, aimX, aimY, sprint);
        }

        // --- Render ---
        RR_BeginFrame(gRenderer);

        rr::DxHandles dxh{};
        if (gRenderer.getDxHandles(dxh) && dxh.ctx) {
            ui2d::SetContext(dxh.ctx, drawW, drawH);

            // Camera VP
            float viewCM[16], projCM[16];
            const float aspect = (drawH > 0) ? (float(drawW) / float(drawH)) : 1.777f;

            const RMath::RVec3 target = V3(0.0f, 0.0f, 0.0f);
            const float cy = std::cos(camYaw), sy = std::sin(camYaw);
            const float cp = std::cos(camPitch), sp = std::sin(camPitch);

            // Orbit camera (simple)
            RMath::RVec3 eye;
            eye.x = target.x + camDist * (sy * cp);
            eye.y = target.y + camDist * (sp);
            eye.z = target.z + camDist * (cy * cp);

            CM_LookAtRH(viewCM, eye, target, V3(0, 1, 0));
            CM_PerspectiveRH(projCM, Deg2Rad(60.0f), aspect, 0.05f, 2000.0f);

            const RMath::RMat4 view = RM_FromF16(viewCM);
            const RMath::RMat4 proj = RM_FromF16(projCM);
            const RMath::RMat4 vp = proj * view;
            simpledx::Init(dxh.dev, g_tiles, tcfg.stride);
            simpledx::SetMVP(dxh.ctx, vp);
            simpledx::DrawSky(dxh.ctx);
            simpledx::DrawTerrain(dxh.ctx);

            // HUD overlays
            DrawProgressBarsTopCenter((uint16_t)drawW, (uint16_t)drawH);
            DrawHUD_MyBars(rt.ents, (uint32_t)rt.my_id.load(), (uint16_t)drawW, (uint16_t)drawH);
        }

        RR_EndFrame(gRenderer);
        RR_Present(gRenderer);

        // basic frame pacing
        auto now = std::chrono::steady_clock::now();
        auto dt = now - lastFrame;
        lastFrame = now;
        (void)dt;
    }

    g_shutting_down.store(true);
    net.Disconnect();

    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}
