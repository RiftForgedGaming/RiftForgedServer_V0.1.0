// RiftForgedClient.hpp
// Public declarations & knobs for RiftForgedClient3D (SDL2 + bgfx + RWire)
// Save as: RiftForgedClient.hpp
#define BX_CONFIG_DEBUG 0
#include <bx/bx.h>

#pragma once

// --- Standard ---
#include <sdl2/SDL.h>
#include <sdl2/SDL_syswm.h>
#include <bgfx/bgfx.h>
#include <bgfx/platform.h>
#include <bx/math.h>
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

// ---------- RiftNet / RFH includes ----------
#include "../RiftNet/include/RiftNet/RiftClient.hpp"
#include "../RiftNet/utilities/Logger/Logger.hpp"
#include "../RiftNet/utilities/TimerResolution/TimerResolution.hpp"

#include "../RiftHandler/src/core/c2s_messages/c2s_messages.hpp"
#include "../RiftHandler/src/core/serialization/rfh_wire_core.hpp"
#include "../RiftHandler/src/core/serialization/rfh_pack_bridge.hpp"
#include "../RiftHandler/src/core/serialization/client_c2s_pack_shims.hpp"
#include "../RiftSyncServer/src/core/Server/RFH_Wire_Decode/rfh_wire_decode.hpp"

namespace RWire = ::RiftHandler::Wire;
namespace C2S = ::RiftHandler::C2S;

// ---------- stb_image ----------
#include "stb_image.h"
// --- RPAK + GLTF ---
#include "../include/rpak.hpp"   // needs fnv1a64() and Rpak::read(uint64_t)
#include "../include/tiny_gltf.h"
namespace RWire = ::RiftHandler::Wire;
namespace C2S = ::RiftHandler::C2S;

// Forward decl: asset pack container (defined in .cpp via "rpak.hpp")
class Rpak;

// ===================== Tunable knobs (exposed) =====================
inline constexpr double kIdleInputDisconnectS = 10.0 * 60.0; // 10 minutes
inline constexpr double kNoPacketsGraceS = 45.0;        // 45s no packets
inline constexpr double kDeadDetectMs = 1200.0;      // 1.2s my-entity missing → respawn hint
inline constexpr float  kCapsuleHalfHeight = 0.001f;      // visual snap offset

// Net health
inline constexpr double   kNoSnapshotGraceS = 8.0;
inline constexpr uint32_t kMinSnapsHealthy = 3;
inline constexpr double   kSustainedLowSnapS = 6.0;
inline constexpr double   kPongTimeoutS = 10.0;
inline constexpr double   kBigPauseReconnectS = 5.0;
inline constexpr double   kMinReconnectGapS = 3.0;

// ===================== Wire helpers =====================
#pragma pack(push,1)
struct WireHeaderRFH_Legacy { uint32_t magic; uint16_t version; uint16_t kind; uint32_t payload; };
#pragma pack(pop)

inline constexpr uint32_t RFH_MAGIC = 0x01484652u; // 'RFH\1' (little-endian)

// Little-endian readers
static inline uint16_t rd16(const uint8_t* p) { return (uint16_t)p[0] | ((uint16_t)p[1] << 8); }
static inline uint32_t rd32(const uint8_t* p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
static inline uint16_t le16(const uint8_t* p) { return rd16(p); }
static inline uint32_t le32(const uint8_t* p) { return rd32(p); }

struct ParsedHeader {
    bool ok = false;
    uint16_t kind = 0;
    uint16_t version = 0;
    uint32_t length = 0;
    size_t   body_off = 0;
};

ParsedHeader TryParseHeaderBoth(const uint8_t* data, size_t len);

// ===================== Client entity snapshot (minimal) =====================
struct MiniT {
    float   px{}, py{}, pz{}, yaw{};
    uint8_t hp{}, will{};
};

// ===================== Token bucket =====================
struct TokenBucket {
    double rate_per_s{ 30.0 }, burst{ 8.0 }, tokens{ 1.0 };
    std::chrono::steady_clock::time_point last = std::chrono::steady_clock::now();
    bool consume(double n = 1.0);
};

// ===================== Async TX worker =====================
class TxWorker {
public:
    struct Item {
        std::vector<uint8_t> bytes;
        RWire::Kind          kind{ (RWire::Kind)0 };
        bool                 priority{ false };
    };

    void start(RiftClientHandle h);
    void stop();
    void on_disconnect();
    void enqueue(std::vector<uint8_t>&& frame, RWire::Kind kind, bool priority);

private:
    void run(std::stop_token st);

    static constexpr size_t kMaxQueue = 256;
    RiftClientHandle        handle_{ nullptr };
    std::jthread            worker_;
    std::atomic<bool>       running_{ false };
    std::mutex              m_;
    std::condition_variable cv_;
    std::deque<Item>        queue_;
};

extern TxWorker g_tx;

// ===================== Net state =====================
struct NetState {
    RiftClientHandle h = nullptr;
    std::atomic<bool> connected{ false };

    std::mutex inbox_mtx;
    std::vector<std::vector<uint8_t>> inbox;
    std::unordered_map<uint32_t, MiniT> ents;

    std::atomic<uint32_t> my_id{ 0 };
    std::atomic<double>   rtt_ms{ -1.0 };
    std::atomic<uint32_t> snaps_this_sec{ 0 };
    uint32_t snaps_last_sec{ 0 };
    std::chrono::steady_clock::time_point sec_tick = std::chrono::steady_clock::now();

    TokenBucket moveLimiter{ 30.0, 8.0, 1.0 };
    TokenBucket actionLimiter{ 15.0, 6.0, 1.0 };
    uint32_t    input_seq{ 0 };
    bool        join_sent{ false };

    // idle/respawn/watchdog
    std::chrono::steady_clock::time_point last_packet = std::chrono::steady_clock::now();
    std::chrono::steady_clock::time_point last_input = std::chrono::steady_clock::now();
    std::chrono::steady_clock::time_point last_my_seen = std::chrono::steady_clock::now();
    std::atomic<bool> awaiting_respawn{ false };
    std::atomic<bool> idle_overlay{ false };
    std::atomic<bool> reconnect_inflight{ false };

    // health tracking
    std::chrono::steady_clock::time_point last_snapshot = std::chrono::steady_clock::now();
    std::chrono::steady_clock::time_point last_pong = std::chrono::steady_clock::now();
    double lowSnapAccumS = 0.0;

    // backoff
    std::chrono::steady_clock::time_point last_reconnect = std::chrono::steady_clock::now();
    int reconnect_attempts = 0;
};

// ===================== Net API =====================
void     OnClientEvent(const RiftEvent* ev, void* user);
namespace RFC {
    bool DecodeSnapshot(const uint8_t* body, size_t blen,
        std::unordered_map<uint32_t, MiniT>& out);
}
void     SendJoinOnce(NetState& st, std::string_view uuid, std::string_view user);
void     SendPing();
void     ComputeAimXYFromAngles(float yaw, float pitch, float& outAx, float& outAy);
void     SendMovement(NetState& st, float strafe, float forward, float yawDir, float aimX, float aimY);
void     NetDrainAndDecode(NetState& st);
void     SendBasicAttack(NetState& st);
void     SendAbilityIntent(NetState& st, uint32_t ability_id);
void     SendAimUpdate(NetState& st, float aimX, float aimY);
bool     Reconnect(NetState& st, const char* host, uint16_t port);

// Template pack+send helper (header-only)
inline RWire::Kind KindFromPacked(const std::vector<uint8_t>& bytes) {
    ParsedHeader ph = TryParseHeaderBoth(bytes.data(), bytes.size());
    return ph.ok ? (RWire::Kind)ph.kind : (RWire::Kind)0;
}
template<class Msg>
inline void TxPackSendT(const Msg& m, bool priority = false) {
    std::vector<uint8_t> out; out.reserve(128);
    ::RiftHandler::Pack(out, m);
    g_tx.enqueue(std::move(out), KindFromPacked(out), priority);
}

// ===================== Simple debug vertex (pos-only) =====================
struct PosOnly {
    float x, y, z;
    static void layout(bgfx::VertexLayout& L); // implemented in .cpp
};

// ===================== Terrain =====================
struct TileKey { int x{}, y{}; bool operator==(const TileKey& o) const { return x == o.x && y == o.y; } };
struct TileKeyHash { size_t operator()(const TileKey& k) const noexcept { return (size_t(uint32_t(k.x)) << 1) ^ size_t(uint32_t(k.y) * 0x9e3779b1u); } };

struct TerrainCfg {
    std::string root = "Terrains";
    int   res = 4096;          // pixels per tile edge
    float mps = 1.0f;          // meters per sample
    std::string pattern = "hm_{x}_{y}.raw";
    float heightRange = 100.0f;
    float heightOffset = 0.0f;
    int   stride = 16;         // mesh stride
};

struct FloatTile {
    int W = 0, H = 0;
    float mps = 1.0f;
    float originX = 0.0f, originY = 0.0f;
    std::vector<float> h;
};

struct TerrainV {
    float x, y, z;
    float nx, ny, nz;
    float u, v;
    static void layout(bgfx::VertexLayout& L); // implemented in .cpp
};

struct TerrainMesh {
    bgfx::VertexBufferHandle vbh = BGFX_INVALID_HANDLE;
    bgfx::IndexBufferHandle  ibh = BGFX_INVALID_HANDLE;
    uint32_t numIdx = 0;
};

struct LoadedTile { TileKey key; FloatTile tile; };

extern bool g_flipRows; // row order flip (toggled at runtime)

// Build / IO
TerrainCfg readTerrainCfgFromEnv(int argc, char** argv);
bool       sampleHeightAt(const TerrainCfg& cfg, float wx, float wz, float& outY);
std::vector<TerrainMesh> loadAllTerrainMeshes(const TerrainCfg& cfg, bool flipWinding);

// Draw
enum class CullMode { Off, CullCW, CullCCW };
void drawTerrain(const std::vector<TerrainMesh>& meshes, CullMode cm, const float* viewProj);

// ===================== GLTF / Mesh (rigid + skinned) =====================
struct MeshPrim { bgfx::VertexBufferHandle vbh; bgfx::IndexBufferHandle ibh; uint32_t numIdx; };
struct SkinnedPrim { bgfx::VertexBufferHandle vbh; bgfx::IndexBufferHandle ibh; uint32_t numIdx; uint32_t skinIndex; };

// Skeleton node (TRS or baked matrix)
struct NodeTRS {
    bool  hasMtx{ false };
    float M[16] = { 0 };
    float t[3] = { 0,0,0 };
    float q[4] = { 0,0,0,1 }; // x,y,z,w
    float s[3] = { 1,1,1 };
    int   parent{ -1 };
};

// Joint palette utilities
inline constexpr uint16_t kMaxJoints = 64;
void BuildBindPosePalette(std::vector<float>& out,
    const std::vector<NodeTRS>& nodes,
    const std::vector<int>& joints,
    const std::vector<float>& invBind);

void UploadJointPaletteSafe();

// Model builders
bool BuildSuperhumanFromGLB(const std::vector<uint8_t>& glb); // tries skinned, falls back to rigid

// Draw helpers
void drawSuperhuman(const float* mtx, uint32_t colorABGR);
void drawSuperhumanSkinned(const float* model, const float* view, const float* proj, uint32_t colorABGR);

// ===================== 2D UI helpers =====================
inline uint32_t RGBA(uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) {
    return (uint32_t(a) << 24) | (uint32_t(b) << 16) | (uint32_t(g) << 8) | uint32_t(r);
}

void SetUIOrtho(uint16_t w, uint16_t h);
void DrawRect2D(float x, float y, float w, float h, uint32_t colorABGR, uint8_t viewId = 1);
void DrawBar2D(float x, float y, float w, float h, float frac, uint32_t back, uint32_t fill);
void DrawHUD_MyBars(const NetState& st, uint16_t scrW, uint16_t scrH);
void DrawNameplates(const NetState& st, const float* view, const float* proj, uint16_t scrW, uint16_t scrH,
    const TerrainCfg& tcfg, bool snapToTerrain);

// ===================== 3D debug draws =====================
void drawGridAt(float cx, float cz, int half = 120, float step = 5.0f);
void drawEntityBox(const float* mtx, uint32_t colorABGR);

// ===================== Misc small helpers =====================
void abgrToFloat4(uint32_t abgr, float out[4]);
bool WorldToScreen(const bx::Vec3& wp, const float* view, const float* proj,
    float vpW, float vpH, float& sx, float& sy);