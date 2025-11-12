// RiftForgedClient running BGFX (WORKING T-POSE, ADDING CAMERA CHANGE)

#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS
#endif
#ifndef BX_CONFIG_DEBUG
#  if defined(NDEBUG)
#    define BX_CONFIG_DEBUG 0
#  else
#    define BX_CONFIG_DEBUG 1
#  endif
#endif


#define NOMINMAX
#define SDL_MAIN_HANDLED
// Build this file without any rendering or bgfx by leaving this as 1.
// If you ever want the old renderer back in this file, set to 0.
#ifndef RIFT_NO_RENDER
#define RIFT_NO_RENDER 1
#endif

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
#include <limits> // NEW: terrain bounds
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

namespace RWire = ::RiftHandler::Wire;
namespace C2S = ::RiftHandler::C2S;

// ---------- stb_image ----------
#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_LINEAR
#define STBI_NO_HDR
#define STBI_NO_FAILURE_STRINGS
#include "stb_image.h"

// --- RPAK + GLTF ---
#include "../include/rpak.hpp"   // needs fnv1a64() and Rpak::read(uint64_t)

#define TINYGLTF_NO_STB_IMAGE
#define TINYGLTF_NO_STB_IMAGE_WRITE
#define TINYGLTF_IMPLEMENTATION
#include "../include/tiny_gltf.h"

static_assert((uint16_t)RWire::Kind::S2C_ProgressHUD == 0x2810, "S2C_ProgressHUD must be 0x2810");
static std::atomic<bool> g_shutting_down{ false };

// Optional: keep a fixed screen-space size (off by default)
static bool  g_pinToPixels = false;      // toggle with 'P'
static float g_targetPixels = 36.0f;      // when pinned, target on-screen height

// Camera info for sizing math (updated each frame)
static bx::Vec3 g_eyeLocal = { 0,1,0 };
static float    g_fovYRad = 60.0f * bx::kPi / 180.0f;
static float    g_screenH = 900.0f;
// ---- Ozz animation state ----
static RF::RigPackage gRigPkg;
static RF::Player     gAnimPlayer;

// Map server clip ids to names → Ozz bank (optional, for later server triggers)
static std::unordered_map<uint16_t, std::string> g_clipNameById;
static std::unordered_map<std::string, uint16_t> g_clipIdByName;
// --- ozz inverse bind (computed once after skeleton load)
static std::vector<std::array<float, 16>> g_invBindF16;

// -- Ozz <-> float[16] conversions (column-major)
static inline void OzzToF16(const ozz::math::Float4x4& M, float out[16]) {
    out[0] = ozz::math::GetX(M.cols[0]);
    out[1] = ozz::math::GetY(M.cols[0]);
    out[2] = ozz::math::GetZ(M.cols[0]);
    out[3] = ozz::math::GetW(M.cols[0]);
    out[4] = ozz::math::GetX(M.cols[1]);
    out[5] = ozz::math::GetY(M.cols[1]);
    out[6] = ozz::math::GetZ(M.cols[1]);
    out[7] = ozz::math::GetW(M.cols[1]);
    out[8] = ozz::math::GetX(M.cols[2]);
    out[9] = ozz::math::GetY(M.cols[2]);
    out[10] = ozz::math::GetZ(M.cols[2]);
    out[11] = ozz::math::GetW(M.cols[2]);
    out[12] = ozz::math::GetX(M.cols[3]);
    out[13] = ozz::math::GetY(M.cols[3]);
    out[14] = ozz::math::GetZ(M.cols[3]);
    out[15] = ozz::math::GetW(M.cols[3]);
}

// -------------- float[16] ops (column-major) using bx --------------
static inline void MulF16(float out[16], const float A[16], const float B[16]) {
    // out = A * B (column-major)
    bx::mtxMul(out, A, B);
}
static inline void InvertF16(float out[16], const float in[16]) {
    // bx::mtxInverse returns void; writes inverse into 'out'
    bx::mtxInverse(out, in);
}


// naive 4x4 inverse (column-major). Replace with your preferred math if you have one.
static bool InvertOzzMat4(const ozz::math::Float4x4& M, ozz::math::Float4x4& out);

// ===== Version gate (launcher + client) =====
namespace Version {
    // Bump when you make an incompatible wire change
    constexpr uint16_t PROTOCOL = 2;

    // Minimum launcher and game client build numbers that are allowed
    constexpr uint32_t MIN_LAUNCHER_BUILD = 1005;
    constexpr uint32_t MIN_CLIENT_BUILD = 1021;

    // Optional allowlist (rolling builds you permit)
    constexpr uint32_t ALLOW_BUILDS[] = { 1021, 1022 };
    inline bool build_allowed(uint32_t b) {
        for (uint32_t x : ALLOW_BUILDS) if (x == b) return true;
        return false;
    }
}

// A tiny ClientHello body layout (LE):
// u16 proto, u16 caps, u32 clientBuild, u32 launcherBuild
struct ClientHelloBody {
    uint16_t proto;
    uint16_t caps;
    uint32_t clientBuild;
    uint32_t launcherBuild;
};

// ---------- idle/respawn policy knobs ----------
//static constexpr double kIdleInputDisconnectS = 10.0 * 60.0; // 10 minutes w/o any input → soft drop
static constexpr double kNoPacketsGraceS = 45.0;        // 45s no packets → assume background throttling, soft drop
static constexpr double kDeadDetectMs = 1200.0;      // if my entity missing this long but snapshots flowing → show respawn
static constexpr float  kCapsuleHalfHeight = 0.001f;        // visual snap offset so capsules sit on ground

// --- network hardening knobs ---
static constexpr double kNoSnapshotGraceS = 8.0;   // if we see zero snapshots for this long, assume stall
static constexpr uint32_t kMinSnapsHealthy = 3;     // <3 snaps/s counts as "low"
static constexpr double kSustainedLowSnapS = 6.0;   // low snaps/s sustained for this many seconds => stall
static constexpr double kPongTimeoutS = 10.0;  // time since last Pong that triggers stall
static constexpr double kBigPauseReconnectS = 5.0;   // a single frame with dt>5s => app was backgrounded; reconnect
static constexpr double kMinReconnectGapS = 3.0;   // don’t reconnect more often than this

static constexpr float kEyeFromCenter = 0.20f;
static constexpr float kCOMToFeet = 1.60f;   // server capsule center offset

// ---------- tiny helpers ----------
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
        if (ver == RWire::kVersion && 8ull + l <= len) {
            ph = { true,kind,ver,l,8 }; return ph;
        }
    }
    if (len >= 12) {
        // legacy magic path unchanged
        uint32_t magic = le32(data + 0); uint16_t ver = le16(data + 4); uint16_t kind = le16(data + 6); uint32_t l = le32(data + 8);
        if (magic == RFH_MAGIC && 12ull + l <= len) { ph = { true,kind,ver,l,12 }; return ph; }
    }
    return ph;
}



// ---------- Minimal entity state ----------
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
static TokenBucket g_txLimiter; // (unused here but kept as tiny example)

// ---- Lightweight projectile classifier (client-only) ----
enum class RKind { Actor, Projectile, Unknown };
// ===== Explicit ID classification (source of truth) =====
// Default: high bit marks projectile IDs. Change to your scheme as needed.
static constexpr uint32_t kProjectileIdMask = 0x80000000u; // e.g., IDs with top bit set are projectiles
static constexpr uint32_t kProjectileIdValue = 0x80000000u; // mask/value pair if you want exact compare

static inline bool isProjectileId(uint32_t id) {
    // Option A (bit-flag): return (id & kProjectileIdMask) != 0;
    // Option B (mask==value): return (id & kProjectileIdMask) == kProjectileIdValue;
    return (id & kProjectileIdMask) != 0;
}

struct Track {
    bx::Vec3 prev{ 0,0,0 };
    bx::Vec3 vel{ 0,0,0 };   // NEW: last-frame velocity in XZ (your mapping)
    float    motionYaw{ 0 }; // NEW: yaw derived from velocity
    double   firstSeen = 0;
    double   lastSeen = 0;
    RKind    kind = RKind::Unknown;
};


static std::unordered_map<uint32_t, Track> g_track;

// Heuristic knobs
static constexpr float  kProjMinSpeed = 2.5f;   // was 3.5f: allow slower server steps
static constexpr double kProjMaxAgeS = 6.0;    // draw tracers longer before GC
static constexpr uint8_t kBarsSumProjectile = 64;
static constexpr double kUnknownGraceS = 0.01;  // was 0.12s: longer newborn grace
static constexpr double kActorLockInS = 0.15;  // NEW: time before Unknown -> Actor


static inline double nowSeconds() {
    using clk = std::chrono::steady_clock;
    static auto t0 = clk::now();
    return std::chrono::duration<double>(clk::now() - t0).count();
}

static inline bool barsLookProjectile(const MiniT& t) {
    // Some servers encode 0 in high/low of anim16, some write tiny noise.
    return (uint16_t(t.hp) + uint16_t(t.will)) <= kBarsSumProjectile;
}

struct ClassifyResult {
    RKind kind;
    bool  looksProjectileByBars;
};

static ClassifyResult classify(uint32_t id, const MiniT& t, double now, float dt) {
    auto& tr = g_track[id];
    const bool first = (tr.firstSeen == 0);
    const bool barsProj = barsLookProjectile(t);

    // === NEW: ID is the authoritative source ===
    if (isProjectileId(id)) {
        if (first) {
            tr.firstSeen = tr.lastSeen = now;
            tr.prev = { t.px, t.pz, t.py }; // your Y<->Z mapping
        }
        tr.kind = RKind::Projectile;
        // compute motion yaw for nicer slug orientation
        bx::Vec3 cur{ t.px, t.pz, t.py };
        float dx = cur.x - tr.prev.x;
        float dz = t.py - tr.prev.z;
        if (dx * dx + dz * dz > 1e-8f) tr.motionYaw = std::atan2(dx, dz);
        tr.prev = cur;
        tr.lastSeen = now;
        return { tr.kind, barsProj };
    }

    // === NEW: non-projectile IDs are Actors immediately ===
    if (first) {
        tr.firstSeen = tr.lastSeen = now;
        tr.prev = { t.px, t.pz, t.py };
        tr.kind = RKind::Actor; // lock immediately
        return { tr.kind, barsProj };
    }

    // Keep your velocity + facing for QoL (doesn't change Actor kind)
    bx::Vec3 cur{ t.px, t.pz, t.py };
    float dx = cur.x - tr.prev.x;
    float dz = t.py - tr.prev.z;
    if (dx * dx + dz * dz > 1e-8f) tr.motionYaw = std::atan2(dx, dz);
    tr.prev = cur;
    tr.lastSeen = now;
    return { tr.kind, barsProj };
}


static void gc_tracks() {
    double now = nowSeconds();
    for (auto it = g_track.begin(); it != g_track.end(); ) {
        const bool oldProj = (it->second.kind == RKind::Projectile) &&
            (now - it->second.firstSeen > kProjMaxAgeS);
        const bool stale = (now - it->second.lastSeen > 8.0);
        if (oldProj || stale) it = g_track.erase(it);
        else ++it;
    }
}

// ---- Lightweight projectile classifier (client-only) ----
// ... barsLookProjectile(..), classify(..), gc_tracks(..) already here ...

// NEW: quick check used by HUD/nameplates (and optionally hit-tests)
static inline bool isProjectileLike(uint32_t id, const MiniT& t)
{
    // NEW: ID is authoritative
    if (isProjectileId(id)) return true;

    // (legacy fallback below)
    if ((uint16_t)t.hp + (uint16_t)t.will <= kBarsSumProjectile)
        return true;

    if (auto it = g_track.find(id); it != g_track.end()) {
        if (it->second.kind == RKind::Projectile) return true;
        if (it->second.kind == RKind::Unknown) {
            const bool barsProj = ((uint16_t)t.hp + (uint16_t)t.will) <= kBarsSumProjectile;
            if (barsProj && (nowSeconds() - it->second.firstSeen) <= kUnknownGraceS)
                return true;
        }
    }
    return false;
}

static inline float slugFacingYaw(uint32_t id, const MiniT& fallback) {
    if (auto it = g_track.find(id); it != g_track.end()) {
        // If your slug still looks sideways, set kAxisFix = BX_PI_HALF or -BX_PI_HALF
        constexpr float kAxisFix = bx::kPiHalf;  // was BX_PI_HALF (undefined)
        return it->second.motionYaw + kAxisFix;
    }
    return fallback.yaw;
}

// ===================== TxWorker =====================
class TxWorker {
public:
    struct Item {
        std::vector<uint8_t> bytes;
        RWire::Kind kind;
        bool priority{ false };
    };

    void start(RiftClientHandle h) {
        stop();
        handle_ = h;
        running_.store(true, std::memory_order_release);
        worker_ = std::jthread([this](std::stop_token st) { run(st); });
    }
    void stop() {
        running_.store(false, std::memory_order_release);
        { std::lock_guard<std::mutex> lk(m_); queue_.clear(); }
        cv_.notify_all();
        if (worker_.joinable()) worker_.request_stop();
    }
    void on_disconnect() { std::lock_guard<std::mutex> lk(m_); queue_.clear(); }
    void enqueue(std::vector<uint8_t>&& frame, RWire::Kind kind, bool priority) {
        if (!running_.load(std::memory_order_acquire)) return;
        Item it{ std::move(frame), kind, priority };
        std::lock_guard<std::mutex> lk(m_);
        if (kind == RWire::Kind::C2S_MovementInput || kind == RWire::Kind::C2S_TurnIntent) {
            for (auto rit = queue_.rbegin(); rit != queue_.rend(); ++rit) {
                if (rit->priority) break;
                if (rit->kind == kind) { *rit = std::move(it); cv_.notify_one(); return; }
            }
        }
        if (queue_.size() >= kMaxQueue) {
            auto itDrop = std::find_if(queue_.begin(), queue_.end(), [](const Item& i) { return !i.priority; });
            if (itDrop != queue_.end()) queue_.erase(itDrop);
            else return;
        }
        queue_.push_back(std::move(it)); cv_.notify_one();
    }

private:
    void run(std::stop_token st) {
        while (!st.stop_requested()) {
            Item item;
            {
                std::unique_lock<std::mutex> lk(m_);
                cv_.wait(lk, [&] { return !queue_.empty() || st.stop_requested() || !running_.load(); });
                if (st.stop_requested() || !running_.load()) break;
                item = std::move(queue_.front()); queue_.pop_front();
            }
            if (handle_ && !item.bytes.empty()) rift_client_send(handle_, item.bytes.data(), (uint32_t)item.bytes.size());
        }
    }
    static constexpr size_t kMaxQueue = 256;
    RiftClientHandle handle_{ nullptr };
    std::jthread worker_;
    std::atomic<bool> running_{ false };
    std::mutex m_;
    std::condition_variable cv_;
    std::deque<Item> queue_;
};
static TxWorker g_tx;
class NetPump {
public:
    void start(RiftClientHandle h) {
        stop();
        handle_ = h;
        running_.store(true, std::memory_order_release);
        worker_ = std::jthread([this](std::stop_token st) {
            // 1 kHz-ish pump with short waits lets kernel coalesce without busy spin
            while (!st.stop_requested() && running_.load(std::memory_order_acquire)) {
                if (handle_) (void)rift_client_poll(handle_, 1); // 1 ms wait
                // light yield so we don't hog a core if handle_ is null
                std::this_thread::sleep_for(std::chrono::milliseconds(0));
            }
            });
    }
    void stop() {
        running_.store(false, std::memory_order_release);
        if (worker_.joinable()) worker_.request_stop();
    }
private:
    RiftClientHandle handle_{ nullptr };
    std::atomic<bool> running_{ false };
    std::jthread worker_;
};
static NetPump g_rx;
// ---------- Net ----------
struct NetState {
    RiftClientHandle h = nullptr;
    std::atomic<bool> connected{ false };
    std::array<uint8_t, 16> sessionSid{};
    bool hasSessionSid{ false };
    std::mutex inbox_mtx;
    std::vector<std::vector<uint8_t>> inbox;
    std::unordered_map<uint32_t, MiniT> ents;

    std::atomic<uint64_t> my_id{ 0 };
    std::atomic<double> rtt_ms{ -1.0 };
    std::atomic<uint64_t> snaps_this_sec{ 0 };
    uint64_t snaps_last_sec{ 0 };
    std::chrono::steady_clock::time_point sec_tick = std::chrono::steady_clock::now();

    TokenBucket turnLimiter{ 90.0, 12.0, 1.0 }; // ~90 Hz budget, small burst
    TokenBucket moveLimiter{ 30.0, 8.0, 1.0 };
    TokenBucket actionLimiter{ 15.0, 6.0, 1.0 };

    uint32_t input_seq{ 0 };
    bool join_sent{ false };
    bool hello_sent{ false };
    uint8_t activeLoadout{ 0 };
    bool    activeSetB{ false };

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

    // backoff/rate-limit
    std::chrono::steady_clock::time_point last_reconnect = std::chrono::steady_clock::now();
    int reconnect_attempts = 0;
};
static void UpdateTracksForFrame(const NetState& st, float dt) {
    const double now = nowSeconds();
    for (const auto& kv : st.ents) {
        classify(kv.first, kv.second, now, dt);
    }
}
// Build MovementInput body in LE and append optional flags (bit0 = sprint)

// Limit aim-only network updates to ~30/s with small burst
static TokenBucket g_aimLimiter{ 30.0, 6.0, 1.0 };


static bool DecodeSnapshot(const uint8_t* body, size_t blen, std::unordered_map<uint32_t, MiniT>& out) {
    if (blen < 18) return false;
    const uint16_t count = le16(body + 16);   // little-endian safe
    const size_t need = 18u + size_t(count) * 22u;
    if (blen < need) return false;

    out.clear();
    const uint8_t* p = body + 18;
    for (uint16_t i = 0; i < count; ++i, p += 22) {
        uint32_t id; float px, py, pz, yaw;
        const uint16_t anim16 = le16(p + 20);              // <-- FIX: read as LE explicitly
        std::memcpy(&id, p + 0, 4);
        std::memcpy(&px, p + 4, 4);
        std::memcpy(&py, p + 8, 4);
        std::memcpy(&pz, p + 12, 4);
        std::memcpy(&yaw, p + 16, 4);
        const uint8_t  hp8 = uint8_t((anim16 >> 8) & 0xFF);
        const uint8_t  will8 = uint8_t(anim16 & 0xFF);
        out[id] = MiniT{ px,py,pz,yaw, hp8, will8 };
    }
    return true;
}

// Forward decl for reconnect
static bool Reconnect(NetState& st, const char* host, uint16_t port);

static void OnClientEvent(const RiftEvent* ev, void* user) {
    auto* st = static_cast<NetState*>(user);
    if (!ev || !st) return;
    switch (ev->type) {
    case RIFT_EVENT_CLIENT_CONNECTED:
        RF_NETWORK_INFO("Client connected.");
        st->connected.store(true, std::memory_order_release);
        st->hello_sent = false;
        st->join_sent = false;
        st->my_id.store(0, std::memory_order_relaxed);
        st->idle_overlay.store(false);
        st->reconnect_inflight.store(false);
        st->awaiting_respawn.store(false);
        st->last_packet = std::chrono::steady_clock::now();
        st->last_snapshot = st->last_packet;
        st->last_pong = st->last_packet;
        st->lowSnapAccumS = 0.0;
        st->reconnect_attempts = 0;
        break;

    case RIFT_EVENT_CLIENT_DISCONNECTED:
        RF_NETWORK_INFO("Client disconnected.");
        st->connected.store(false, std::memory_order_release);
        g_tx.on_disconnect();
        g_rx.stop();
        st->idle_overlay.store(true); // <- optional quality-of-life for visibility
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
}

static inline RWire::Kind KindFromPacked(const std::vector<uint8_t>& bytes) {
    auto ph = TryParseHeaderBoth(bytes.data(), bytes.size());
    return ph.ok ? (RWire::Kind)ph.kind : RWire::Kind(0);
}
template<class Msg>
static void TxPackSend(const Msg& m, bool priority = false) {
    std::vector<uint8_t> out; out.reserve(128);
    ::RiftHandler::Pack(out, m);
    g_tx.enqueue(std::move(out), KindFromPacked(out), priority);
}
// ---- Raw-wire helpers for minimal frames (no RFH message needed) ----
static void SendRawFrame(RWire::Kind kind, const void* body, uint32_t blen) {
    std::vector<uint8_t> out;
    out.reserve(8 + blen);
    ::RiftHandler::Wire::Header hh{
        static_cast<uint16_t>(kind),
        ::RiftHandler::Wire::kVersion,
        blen
    };
    ::RiftHandler::Wire::PackHeader(out, hh);
    if (blen && body) {
        const uint8_t* p = reinterpret_cast<const uint8_t*>(body);
        out.insert(out.end(), p, p + blen);
    }
    // priority not needed here
    g_tx.enqueue(std::move(out), kind, /*priority=*/true);
}
// Send a 16-byte uniqueidentifier as the session token.
static void SendSessionToken(const std::array<uint8_t, 16>& sid) {
    SendRawFrame(RWire::Kind::C2S_SessionToken, sid.data(), 16u);
}

static void SendMovementRawWithFlags(NetState& st,
    float strafe, float forward, float aimX, float aimY, bool sprint)
{
    // Body layout (LE), matching server fast-path expectations:
    // u64 client_timestamp_ms
    // u32 input_sequence
    // float[3] local_direction_intent (x,y,z)
    // float[3] aim_direction (x,y,z)
    // u32 reserved (0)  <-- server's "+4" in the size check
    // [optional] u8 flags (bit0 = sprint)
    std::vector<uint8_t> body; body.reserve(41);
    auto put_u8 = [&](uint8_t v) { body.push_back(v); };
    auto put_u32 = [&](uint32_t v) { for (int i = 0; i < 4; i++) put_u8(uint8_t((v >> (8 * i)) & 0xFF)); };
    auto put_u64 = [&](uint64_t v) { for (int i = 0; i < 8; i++) put_u8(uint8_t((v >> (8 * i)) & 0xFF)); };
    auto put_f32 = [&](float f) { uint32_t u; std::memcpy(&u, &f, 4); put_u32(u); };

    const uint64_t nowMs = (uint64_t)SDL_GetTicks64();
    put_u64(nowMs);
    put_u32(++st.input_seq);

    // local intent is { -strafe, forward, 0 } to match your server’s use
    put_f32(-strafe); put_f32(forward); put_f32(0.0f);

    // aim dir in local space (you already compute aimX, aimY)
    put_f32(aimX); put_f32(aimY); put_f32(0.0f);

    // reserved u32 so the base size is 40 bytes
    put_u32(0u);
    static constexpr uint8_t MF_SPRINT = 0x01;

    // optional flags
    if (sprint) put_u8(MF_SPRINT); // MF_SPRINT

    SendRawFrame(RWire::Kind::C2S_MovementInput, body.data(), (uint32_t)body.size());
}
// Send ClientHello once per connection (launcher+client version info)
static void SendClientHello(NetState& st) {
    if (st.hello_sent) return;
    ClientHelloBody b{};
    b.proto = Version::PROTOCOL;   // u16
    b.caps = 0;                   // u16 (reserve for zstd, etc)
    b.clientBuild = Version::MIN_CLIENT_BUILD;   // fill real build if you have it
    b.launcherBuild = Version::MIN_LAUNCHER_BUILD; // fill real launcher build

    SendRawFrame(RWire::Kind::C2S_ClientHello, &b, sizeof(b));
    st.hello_sent = true;
}

// Inventory: request summary (no body needed)
static void SendRequestInventory() {
    SendRawFrame(RWire::Kind::C2S_RequestInventory, nullptr, 0);
}

// Swap active set A<->B on the active loadout
static void SendSwapActiveSet() {
    SendRawFrame(RWire::Kind::C2S_SwapActiveSet, nullptr, 0);
}

// Set active loadout (0..2)
static void SendSetActiveLoadout(uint8_t L) {
    SendRawFrame(RWire::Kind::C2S_SetActiveLoadout, &L, 1);
}

static void SendJoinOnce(NetState& st, std::string_view uuid, std::string_view user) {
    if (st.join_sent || !st.connected.load()) return;
    C2S::JoinRequestMsg j{};
    const uint64_t now_ms = (uint64_t)std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    j.client_timestamp_ms = now_ms;
    std::memset(j.character_id_to_load, 0, sizeof(j.character_id_to_load));
    std::memcpy(j.character_id_to_load, uuid.data(), std::min(uuid.size(), sizeof(j.character_id_to_load)));
    std::memset(j.username, 0, sizeof(j.username));
    std::memcpy(j.username, user.data(), std::min(user.size(), sizeof(j.username) - 1));
    TxPackSend(j, /*priority=*/true);
    RF_NETWORK_INFO("JoinRequest sent user='{}' uuid='{}'", std::string(user), std::string(uuid));
    st.join_sent = true;
}
static void SendPing() { C2S::PingMsg p{}; p.client_timestamp_ms = (uint64_t)SDL_GetTicks64(); TxPackSend(p, false); }

static inline void ComputeAimXYFromAngles(float yaw, float /*pitch*/, float& outAx, float& outAy)
{
    outAx = -std::sinf(yaw);
    outAy = -std::cosf(yaw);   // <-- was +cosf
    const float len = std::sqrt(outAx * outAx + outAy * outAy);
    if (len > 1e-4f) { outAx /= len; outAy /= len; }
    else { outAx = 0.0f; outAy = -1.0f; } // arbitrary safe default
}

static void SendMovement(NetState& st, float strafe, float forward, float /*yawDir*/, float aimX, float aimY) {
    C2S::MovementInputMsg m{};
    m.client_timestamp_ms = (uint64_t)SDL_GetTicks64();
    m.input_sequence = ++st.input_seq;
    m.local_direction_intent = { -strafe, forward, 0.0f };
    m.aim_direction = { aimX, aimY, 0.0f };
    TxPackSend(m, false);
}

static void SendTurnDelta(NetState& st, float deltaDeg) {
    if (std::fabs(deltaDeg) < 0.001f) return;
    if (!st.turnLimiter.consume()) return;
    C2S::TurnIntentMsg t{};
    t.client_timestamp_ms = (uint64_t)SDL_GetTicks64();
    t.turn_delta_degrees = deltaDeg;
    TxPackSend(t, false);
}


// 1) Cardinal intent for single-key presses.
//    For diagonals we'll still set an intent (usually Forward) but the server will use the hint.
static C2S::RiftStepDirectionalIntent ComputeRiftIntent(bool w, bool a, bool s, bool d) {
    using I = C2S::RiftStepDirectionalIntent;
    const int sum = (w ? 1 : 0) + (a ? 1 : 0) + (s ? 1 : 0) + (d ? 1 : 0);
    if (sum == 1) {
        if (w) return I::Intentional_Forward;
        if (s) return I::Intentional_Backward;
        if (a) return I::Intentional_Left;
        if (d) return I::Intentional_Right;
    }
    // Multi-key or no-key default: backward dodge is your chosen default.
    return I::Default_Backward;
}

// 2) Build a local-space hint vector from keys: x = strafe (right+ / left-), y = forward (up+ / down-).
static inline void BuildLocalHintFromKeys(bool w, bool a, bool s, bool d, float& outX, float& outY) {
    const int fw = (w ? 1 : 0) - (s ? 1 : 0);   // +forward, -back
    const int sx = (d ? 1 : 0) - (a ? 1 : 0);   // +right, -left
    outX = float(sx);
    outY = float(fw);
}

// 3) Send function that chooses between key-diagonal hint or a real aim vector.
static void SendRiftStep(NetState& st,
    bool w, bool a, bool s, bool d,
    bool useAimVector = false,
    float aimX = 0.0f, float aimY = 0.0f)
{
    if (!st.actionLimiter.consume()) return;

    C2S::RiftStepActivationMsg r{};
    r.client_timestamp_ms = (uint64_t)SDL_GetTicks64();

    // Intent always set (used by server if no hint; also useful for animation on client).
    r.directional_intent = ComputeRiftIntent(w, a, s, d);

    // Prefer a real aim vector if requested; otherwise derive from keys (enables diagonals).
    float hx = 0.0f, hy = 0.0f;
    if (useAimVector) {
        hx = aimX;  // already in local strafe/forward space if you choose to feed it that way
        hy = aimY;
    }
    else {
        BuildLocalHintFromKeys(w, a, s, d, hx, hy);
    }

    const float m2 = hx * hx + hy * hy;
    if (m2 > 1e-5f) {
        r.flags |= C2S::RiftStepActivationMsg::RSF_HAS_HINT_TARGET;
        r.client_hint_target = { hx, hy, 0.0f };
    }

    TxPackSend(r, true);
}

enum class InvWhere : uint8_t { Bag = 0, Armor = 1, Weapon = 2 };

struct InventoryRowC {
    uint64_t iid{ 0 };
    uint32_t defId{ 0 };
    InvWhere where{ InvWhere::Bag };
    uint8_t  a{ 0 }, b{ 0 }, c{ 0 }; // Armor: a=slotIdx; Weapon: a=loadout, b=set(0=A/1=B), c=hand(0=main/1=off)
};

// quick LE readers
static inline bool rd_u8(const uint8_t*& p, const uint8_t* e, uint8_t& v) { if (p + 1 > e) return false; v = *p++; return true; }
static inline bool rd_u32(const uint8_t*& p, const uint8_t* e, uint32_t& v) { if (p + 4 > e) return false; v = rd32(p); p += 4; return true; }
static inline bool rd_u64(const uint8_t*& p, const uint8_t* e, uint64_t& v) { if (p + 8 > e) return false; uint64_t x = 0; for (int i = 0; i < 8; i++) x |= uint64_t(p[i]) << (8 * i); p += 8; v = x; return true; }
// === Progress HUD state ===
static bool     g_hasProgress = false;
static uint16_t g_resLevel = 1;
static uint32_t g_resXP = 0, g_resXPMax = 1;
static uint16_t g_classLevel = 1;
static uint32_t g_classXP = 0, g_classXPMax = 1;

static std::vector<InventoryRowC> g_invRows;
static bool   g_showInv = false;
static double g_invShowUntil = 0.0;
static bool   g_invSticky = false;

static void NetDrainAndDecode(NetState& st) {
    auto now = std::chrono::steady_clock::now();
    if (now - st.sec_tick >= std::chrono::seconds(1)) {
        st.snaps_last_sec = st.snaps_this_sec.exchange(0);
        st.sec_tick = now;
    }

    std::vector<std::vector<uint8_t>> local;
    {
        std::lock_guard<std::mutex> lk(st.inbox_mtx);
        local.swap(st.inbox);
    }

    for (auto& frame : local) {
        auto ph = TryParseHeaderBoth(frame.data(), frame.size());
        if (!ph.ok) continue;

        const auto   kind = (RWire::Kind)ph.kind;
        const uint8_t* body = frame.data() + ph.body_off;
        const size_t blen = ph.length;

        if (kind == RWire::Kind::S2C_JoinSuccess) {
            if (blen >= 4) {
                uint32_t id{};
                std::memcpy(&id, body, 4);
                st.my_id.store(id);
                st.last_my_seen = std::chrono::steady_clock::now();
            }
            continue;
        }

        if (kind == RWire::Kind::S2C_Snapshot) {
            std::unordered_map<uint32_t, MiniT> tmp;
            if (DecodeSnapshot(body, blen, tmp)) {
                st.ents.swap(tmp);
                st.snaps_this_sec.fetch_add(1);
                st.last_snapshot = std::chrono::steady_clock::now();
            }
            continue;
        }

        if (kind == RWire::Kind::S2C_Pong) {
            if (blen >= 16) {
                uint64_t cts{}; std::memcpy(&cts, body, 8);
                double now_ms = (double)SDL_GetTicks64();
                st.rtt_ms.store(now_ms - (double)cts);
            }
            st.last_pong = std::chrono::steady_clock::now();
            continue;
        }
        // ---- S2C: Progress HUD (class/resonance levels + XP)
        if (kind == (RWire::Kind)0x2810 /* S2C_ProgressHUD */) {
            const uint8_t* p = body; const uint8_t* e = body + blen;
            auto ru16 = [&](uint16_t& v)->bool { if (p + 2 > e) return false; v = (uint16_t)p[0] | (uint16_t(p[1]) << 8); p += 2; return true; };
            uint16_t cl = 0, rl = 0; uint32_t cx = 0, cxMax = 1, rx = 0, rxMax = 1;

            if (!ru16(cl)) continue;
            if (!rd_u32(p, e, cx)) continue;
            if (!rd_u32(p, e, cxMax)) continue;
            if (!ru16(rl)) continue;
            if (!rd_u32(p, e, rx)) continue;
            if (!rd_u32(p, e, rxMax)) continue;

            g_classLevel = cl; g_classXP = cx; g_classXPMax = std::max(1u, cxMax);
            g_resLevel = rl; g_resXP = rx; g_resXPMax = std::max(1u, rxMax);
            g_hasProgress = true;
            spdlog::info("[progress] class L{} {}/{} | resonance L{} {}/{}",
                (unsigned)g_classLevel, g_classXP, g_classXPMax,
                (unsigned)g_resLevel, g_resXP, g_resXPMax);
            continue;
        }

        // ---- S2C: InventorySummary ----
        if (kind == RWire::Kind::S2C_InventorySummary) {
            const uint8_t* p = body; const uint8_t* e = body + blen;
            uint32_t activeL = 0, N = 0; uint8_t setB = 0;
            if (!rd_u32(p, e, activeL)) continue;
            if (!rd_u8(p, e, setB))    continue;
            if (!rd_u32(p, e, N))       continue;

            g_invRows.clear();
            g_invRows.reserve(N);
            for (uint32_t i = 0; i < N; i++) {
                InventoryRowC r{}; uint8_t where = 0;
                if (!rd_u64(p, e, r.iid))   continue;
                if (!rd_u32(p, e, r.defId)) continue;
                if (!rd_u8(p, e, where))   continue; r.where = static_cast<InvWhere>(where);
                if (!rd_u8(p, e, r.a))     continue;
                if (!rd_u8(p, e, r.b))     continue;
                if (!rd_u8(p, e, r.c))     continue;
                g_invRows.push_back(r);
            }
            st.activeLoadout = static_cast<uint8_t>(activeL);
            st.activeSetB = (setB != 0);
            // ensure visible if sticky, and refresh timeout if non-sticky
            if (g_invSticky) {
                g_showInv = true;
            }
            else if (g_showInv) {
                g_invShowUntil = nowSeconds() + 5.0; // keep visible a bit longer after update
            }

            // show for 5s
            g_showInv = true;
            g_invShowUntil = nowSeconds() + 5.0;

            spdlog::info("[inv] rows={} L{} {}",
                (unsigned long long)g_invRows.size(),
                (int)st.activeLoadout,
                st.activeSetB ? "B" : "A");

            continue;
        }

        // ---- S2C: ActiveSetChanged ----
        if (kind == RWire::Kind::S2C_ActiveSetChanged) {
            const uint8_t* p = body; const uint8_t* e = body + blen;
            uint32_t activeL = 0; uint8_t setB = 0;
            if (!rd_u32(p, e, activeL)) continue;
            if (!rd_u8(p, e, setB))    continue;

            st.activeLoadout = static_cast<uint8_t>(activeL);
            st.activeSetB = (setB != 0);

            spdlog::info("[inv] now L{} {}", (int)st.activeLoadout, st.activeSetB ? "B" : "A");
            continue;
        }

#ifdef RWire_S2C_DeathState_DEFINED
        if (kind == RWire::Kind::S2C_DeathState) {
            st.awaiting_respawn.store(true);
            continue;
        }
#endif
#ifdef RWire_S2C_Respawned_DEFINED
        if (kind == RWire::Kind::S2C_Respawned) {
            st.awaiting_respawn.store(false);
            continue;
        }
#endif
    }
}


static void SendBasicAttack(NetState& st) { if (!st.actionLimiter.consume()) return; C2S::BasicAttackIntentMsg a{}; a.client_timestamp_ms = (uint64_t)SDL_GetTicks64(); TxPackSend(a, true); }
static void SendAbilityIntent(NetState& st, uint32_t ability_id) { if (!st.actionLimiter.consume()) return; C2S::UseAbilityMsg u{}; u.client_timestamp_ms = (uint64_t)SDL_GetTicks64(); u.ability_id = ability_id; TxPackSend(u, true); }
static void SendAimUpdate(NetState& st, float aimX, float aimY) { C2S::MovementInputMsg m{}; m.client_timestamp_ms = (uint64_t)SDL_GetTicks64(); m.input_sequence = ++st.input_seq; m.local_direction_intent = { 0,0,0 }; m.aim_direction = { aimX,aimY,0 }; TxPackSend(m, false); }

static constexpr uint32_t kHeavyAttackAbilityId = 20001;
static constexpr uint32_t kAbilitySlotIds[5] = { 30001, 30002, 30003, 30004, 30005 };

// ---------- debug pipeline ----------
struct PosOnly { float x, y, z; static void layout(bgfx::VertexLayout& L) { L.begin().add(bgfx::Attrib::Position, 3, bgfx::AttribType::Float).end(); } };
static bgfx::ProgramHandle      g_prog = BGFX_INVALID_HANDLE;
static bgfx::UniformHandle      u_tint = BGFX_INVALID_HANDLE;
static bgfx::VertexLayout       g_vlayout;
static bgfx::VertexBufferHandle g_vbCube = BGFX_INVALID_HANDLE;
static bgfx::IndexBufferHandle  g_ibCube = BGFX_INVALID_HANDLE;
static bgfx::UniformHandle u_mvp = BGFX_INVALID_HANDLE;

// --- RPAK + model globals ---
static std::unique_ptr<Rpak> gPack;

struct MeshPrim { bgfx::VertexBufferHandle vbh; bgfx::IndexBufferHandle ibh; uint32_t numIdx; };
static std::vector<MeshPrim> g_superhuman; // fallback (pos-only)

// === SKINNED PIPELINE ===
static bgfx::ProgramHandle g_skinProg = BGFX_INVALID_HANDLE;
static bgfx::VertexLayout  g_skinLayout;
// NOTE: u_modelViewProj is predefined; don't create it.
static bgfx::UniformHandle u_jointA = BGFX_INVALID_HANDLE; // 0..47
static bgfx::UniformHandle u_jointB = BGFX_INVALID_HANDLE; // 48..63
static constexpr uint16_t   kMaxJoints = 64;

struct SkinnedPrim { bgfx::VertexBufferHandle vbh; bgfx::IndexBufferHandle ibh; uint32_t numIdx; uint32_t skinIndex; };
struct SkinnedV {
    float x, y, z;      // POSITION
    float nx, ny, nz;   // NORMAL
    float u, v;         // TEXCOORD0
    uint8_t jx, jy, jz, jw;   // INDICES (u8)
    uint8_t wx, wy, wz, ww;   // WEIGHTS (UNORM8)
    static void layout(bgfx::VertexLayout& L) {
        L.begin()
            .add(bgfx::Attrib::Position, 3, bgfx::AttribType::Float)
            // NOTE: normals are floats; NOT normalized
            .add(bgfx::Attrib::Normal, 3, bgfx::AttribType::Float, false /*normalized*/)
            .add(bgfx::Attrib::TexCoord0, 2, bgfx::AttribType::Float)
            // a_indices : u8vec4 (not normalized)
            .add(bgfx::Attrib::Indices, 4, bgfx::AttribType::Uint8, false)
            // a_weight  : UNORM8 → normalized=true
            .add(bgfx::Attrib::Weight, 4, bgfx::AttribType::Uint8, true)
            .end();
    }
};

static std::vector<SkinnedPrim> g_superSkinned;
static const uint8_t* AccessorPtr(const tinygltf::Model& m, const tinygltf::Accessor& a, size_t& strideOut) {
    const auto& bv = m.bufferViews[a.bufferView];
    const auto& bf = m.buffers[bv.buffer];
    strideOut = bv.byteStride ? bv.byteStride : tinygltf::GetComponentSizeInBytes(a.componentType) *
        tinygltf::GetNumComponentsInType(a.type);
    return bf.data.data() + bv.byteOffset + a.byteOffset;
}

// Skeleton data
struct NodeTRS {
    bool  hasMtx{ false };
    float M[16] = { 0 };
    float t[3] = { 0,0,0 };
    float q[4] = { 0,0,0,1 }; // x,y,z,w
    float s[3] = { 1,1,1 };
    int   parent{ -1 };
};

// Column-major 4x4 from quaternion (x,y,z,w)
static void quatToMtx(float* out, const float q[4]) {
    const float x = q[0], y = q[1], z = q[2], w = q[3];
    const float xx = x * x, yy = y * y, zz = z * z;
    const float xy = x * y, xz = x * z, yz = y * z;
    const float wx = w * x, wy = w * y, wz = w * z;

    out[0] = 1.0f - 2.0f * (yy + zz);
    out[1] = 2.0f * (xy + wz);
    out[2] = 2.0f * (xz - wy);
    out[3] = 0.0f;

    out[4] = 2.0f * (xy - wz);
    out[5] = 1.0f - 2.0f * (xx + zz);
    out[6] = 2.0f * (yz + wx);
    out[7] = 0.0f;

    out[8] = 2.0f * (xz + wy);
    out[9] = 2.0f * (yz - wx);
    out[10] = 1.0f - 2.0f * (xx + yy);
    out[11] = 0.0f;

    out[12] = 0.0f; out[13] = 0.0f; out[14] = 0.0f; out[15] = 1.0f;
}

static std::vector<NodeTRS> g_nodes;
static std::vector<int>     g_skinJoints;   // node indices per joint
static std::vector<float>   g_invBind;      // 16*J
static std::vector<float>   g_palette;      // 16*J
struct AnimSampler { std::vector<float> input; std::vector<float> output; int comps = 0; std::string interp; };
struct AnimChannel { int sampler = -1; int targetNode = -1; enum { T, R, S } path; };
struct Animation { std::string name; std::vector<AnimSampler> samplers; std::vector<AnimChannel> channels; float duration = 0.f; };

static std::vector<Animation> g_anims;
static int g_activeAnim = -1;
static float g_animTime = 0.f; // seconds, loops

// ---------- shader loading ----------
static bgfx::ShaderHandle loadShader(const char* path) {
    FILE* f = nullptr; fopen_s(&f, path, "rb");
    if (!f) { spdlog::critical("Failed to open shader '{}'", path); return BGFX_INVALID_HANDLE; }
    fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
    const bgfx::Memory* mem = bgfx::alloc(uint32_t(sz + 1));
    fread(mem->data, 1, sz, f); fclose(f); mem->data[sz] = 0;
    return bgfx::createShader(mem);
}
static bgfx::ProgramHandle makeProgram(const char* vs, const char* fs) {
    auto v = loadShader(vs); auto f = loadShader(fs);
    if (!bgfx::isValid(v) || !bgfx::isValid(f)) { spdlog::critical("Missing shader bins. Expect '{}','{}' in working dir.", vs, fs); return BGFX_INVALID_HANDLE; }
    return bgfx::createProgram(v, f, true);
}

static inline void abgrToFloat4(uint32_t abgr, float out[4]) {
    out[0] = ((abgr >> 0) & 0xff) / 255.0f; // R
    out[1] = ((abgr >> 8) & 0xff) / 255.0f; // G
    out[2] = ((abgr >> 16) & 0xff) / 255.0f; // B
    out[3] = ((abgr >> 24) & 0xff) / 255.0f; // A
}

// ======== UI / 2D helpers ========
static inline uint32_t RGBA(uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) {
    return (uint32_t(a) << 24) | (uint32_t(b) << 16) | (uint32_t(g) << 8) | uint32_t(r);
}
static void SetUIOrtho(uint16_t w, uint16_t h) {
    float view2d[16]; bx::mtxIdentity(view2d);
    float proj2d[16]; bx::mtxOrtho(proj2d, 0.0f, float(w), float(h), 0.0f, 0.0f, 1000.0f, 0.0f, bgfx::getCaps()->homogeneousDepth);
    bgfx::setViewTransform(1, view2d, proj2d); bgfx::setViewRect(1, 0, 0, w, h); bgfx::touch(1);
}
static void DrawRect2D(float x, float y, float w, float h, uint32_t colorABGR, uint8_t viewId = 1) {
    if (!bgfx::isValid(g_prog) || !bgfx::isValid(u_tint)) return;
    const uint32_t vNeeded = 4, iNeeded = 6;
    if (bgfx::getAvailTransientVertexBuffer(vNeeded, g_vlayout) < vNeeded ||
        bgfx::getAvailTransientIndexBuffer(iNeeded) < iNeeded) return;
    bgfx::TransientVertexBuffer tvb; bgfx::allocTransientVertexBuffer(&tvb, vNeeded, g_vlayout);
    bgfx::TransientIndexBuffer  tib; bgfx::allocTransientIndexBuffer(&tib, iNeeded);
    PosOnly* v = reinterpret_cast<PosOnly*>(tvb.data);
    v[0] = { x,     y,     0.0f }; v[1] = { x + w, y,     0.0f };
    v[2] = { x + w, y + h, 0.0f }; v[3] = { x,     y + h, 0.0f };
    uint16_t* idx = reinterpret_cast<uint16_t*>(tib.data);
    idx[0] = 0; idx[1] = 1; idx[2] = 2; idx[3] = 0; idx[4] = 2; idx[5] = 3;
    float I[16]; bx::mtxIdentity(I); float tint[4]; abgrToFloat4(colorABGR, tint);
    const uint64_t state = BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A | BGFX_STATE_BLEND_ALPHA | BGFX_STATE_MSAA;
    bgfx::setTransform(I); bgfx::setVertexBuffer(0, &tvb); bgfx::setIndexBuffer(&tib);
    bgfx::setUniform(u_tint, tint); bgfx::setState(state); bgfx::submit(viewId, g_prog);
}
static inline void mulMtxVec(const float* M, float x, float y, float z, float w, float out[4]) {
    out[0] = M[0] * x + M[4] * y + M[8] * z + M[12] * w;
    out[1] = M[1] * x + M[5] * y + M[9] * z + M[13] * w;
    out[2] = M[2] * x + M[6] * y + M[10] * z + M[14] * w;
    out[3] = M[3] * x + M[7] * y + M[11] * z + M[15] * w;
}
static bool WorldToScreen(const bx::Vec3& wp, const float* view, const float* proj, float vpW, float vpH, float& sx, float& sy) {
    float v[4]; mulMtxVec(view, wp.x, wp.y, wp.z, 1.0f, v);
    float c[4]; mulMtxVec(proj, v[0], v[1], v[2], v[3], c);
    if (c[3] <= 0.00001f) return false;
    const float invW = 1.0f / c[3]; const float ndcX = c[0] * invW; const float ndcY = c[1] * invW;
    sx = (ndcX * 0.5f + 0.5f) * vpW; sy = (-ndcY * 0.5f + 0.5f) * vpH; return true;
}
static void DrawBar2D(float x, float y, float w, float h, float frac, uint32_t back, uint32_t fill) {
    frac = std::clamp(frac, 0.0f, 1.0f); DrawRect2D(x, y, w, h, back); DrawRect2D(x, y, w * frac, h, fill);
}
static const char* WhereStr(InvWhere w) {
    switch (w) {
    case InvWhere::Bag: return "Bag";
    case InvWhere::Armor: return "Armor";
    case InvWhere::Weapon: return "Weapon";
    default: return "?";
    }
}
static const char* HandStr(uint8_t h) { return h == 0 ? "Main" : "Off"; }
static const char* SetStr(uint8_t s) { return s == 0 ? "A" : "B"; }

static void DrawInventoryOverlay(uint16_t scrW, uint16_t scrH,
    uint8_t activeLoadout, bool activeSetB)
{
    if (!g_showInv) return;
    if (nowSeconds() > g_invShowUntil) { g_showInv = false; return; }

    // Panel background (view 1)
    SetUIOrtho(scrW, scrH);
    const float panelW = std::min<float>(680.0f, scrW * 0.9f);
    const float panelH = std::min<float>(std::max<float>(220.0f, 24.0f * 14.0f), scrH * 0.9f);
    const float x = 24.0f, y = 64.0f;
    DrawRect2D(x, y, panelW, panelH, RGBA(0, 0, 0, 200));

    // Text (dbg overlay)
    // Header
    bgfx::dbgTextPrintf(2, 6, 0x0F, "Inventory  (Active: L%u Set%s)  [I shows 5s]",
        (unsigned)activeLoadout, activeSetB ? "B" : "A");

    // Column titles
    const int startRow = 8;
    bgfx::dbgTextPrintf(2, startRow + 0, 0x0B, "%-6s  %-10s  %-10s  %-10s  %-10s",
        "Where", "Loadout", "Set", "Hand", "DefId");
    bgfx::dbgTextPrintf(2, startRow + 1, 0x07, "-------------------------------------------------------------");

    // Rows (limit to ~12-14 lines to fit)
    const int maxRows = 14;
    int line = startRow + 2;
    int shown = 0;

    for (const auto& r : g_invRows) {
        if (shown >= maxRows) break;

        switch (r.where) {
        case InvWhere::Bag: {
            bgfx::dbgTextPrintf(2, line, 0x0A, "%-6s  %-10s  %-10s  %-10s  %-10u",
                WhereStr(r.where), "-", "-", "-", (unsigned)r.defId);
            break;
        }
        case InvWhere::Armor: {
            // r.a = slot index (server used enum index)
            bgfx::dbgTextPrintf(2, line, 0x0A, "%-6s  %-10s  %-10s  %-10s  %-10u  (slot=%u)",
                WhereStr(r.where), "-", "-", "-", (unsigned)r.defId, (unsigned)r.a);
            break;
        }
        case InvWhere::Weapon: {
            // r.a=loadout, r.b=setAB, r.c=hand
            bgfx::dbgTextPrintf(2, line, 0x0A, "%-6s  L%-9u  %-10s  %-10s  %-10u",
                WhereStr(r.where), (unsigned)r.a, SetStr(r.b), HandStr(r.c), (unsigned)r.defId);
            break;
        }
        default:
            bgfx::dbgTextPrintf(2, line, 0x0C, "%-6s  %-10s  %-10s  %-10s  %-10u",
                "?", "-", "-", "-", (unsigned)r.defId);
            break;
        }

        ++line;
        ++shown;
    }

    if ((int)g_invRows.size() > shown) {
        bgfx::dbgTextPrintf(2, line + 1, 0x08, "... (%u more)", (unsigned)((int)g_invRows.size() - shown));
    }
}

static void DrawProgressBarsTopCenter(uint16_t scrW, uint16_t scrH)
{
    if (!g_hasProgress) return;

    // 2D view already set by SetUIOrtho(); we’ll reuse view 1
    const float panelW = 520.0f;
    const float barH = 14.0f;
    const float gap = 8.0f;
    const float y0 = 8.0f;                         // top padding
    const float x = (scrW - panelW) * 0.5f;       // centered

    auto drawBar = [&](float y, const char* label,
        uint32_t cur, uint32_t max, float pct)
        {
            // back
            DrawRect2D(x, y, panelW, barH, RGBA(18, 18, 18, 210));
            // fill
            const float w = panelW * std::clamp(pct, 0.0f, 1.0f);
            DrawRect2D(x, y, w, barH, RGBA(70, 150, 255, 230));

            // text line (debug text uses char grid; print just above the bar)
            // left: label + "#/#", right: "%", center: Level
            const int row = 0 + (int)std::round(y / 12.0f); // rough fit for default font

            char left[80];  std::snprintf(left, sizeof(left), "%s %u/%u", label, cur, max);
            char right[32]; std::snprintf(right, sizeof(right), "%.0f%%", pct * 100.0f);

            // left anchored: column so it roughly aligns with x
            int colLeft = (int)std::round((x) / 8.0f);           // 8 px/char approx
            int colRight = (int)std::round((x + panelW - 64) / 8.0f); // shove to the right side

            bgfx::dbgTextPrintf(colLeft, row, 0x0F, "%s", left);
            bgfx::dbgTextPrintf(colRight, row, 0x0F, "%s", right);
        };

    const float resPct = (g_resXPMax ? (float)g_resXP / (float)g_resXPMax : 0.0f);
    const float classPct = (g_classXPMax ? (float)g_classXP / (float)g_classXPMax : 0.0f);

    // titles (levels) centered above bars
    const int titleRow = 0 + (int)std::round((y0 - 2.0f) / 12.0f);
    const int colCenter = (int)std::round((scrW / 2.0f) / 8.0f);
    bgfx::dbgTextPrintf(colCenter - 8, titleRow + 0, 0x0E, "Resonance Lv %u", (unsigned)g_resLevel);
    drawBar(y0 + 12.0f, "Resonance", g_resXP, g_resXPMax, resPct);

    bgfx::dbgTextPrintf(colCenter - 7, titleRow + 2, 0x0E, "Class Lv %u", (unsigned)g_classLevel);
    drawBar(y0 + 12.0f + barH + gap, "Class    ", g_classXP, g_classXPMax, classPct);
}

static void DrawHUD_MyBars(const NetState& st, uint16_t scrW, uint16_t scrH) {
    const uint32_t my = st.my_id.load();
    auto it = st.ents.find(my);
    if (it == st.ents.end()) return;

    const MiniT& me = it->second;
    const float hpFrac = float(me.hp) / 255.0f;
    const float willFrac = float(me.will) / 255.0f;

    const float bw = 220.0f, bh = 12.0f, gap = 6.0f, margin = 20.0f;
    const float x0 = float(scrW) - margin - bw;
    const float y0 = margin;

    const uint32_t back = RGBA(28, 28, 28, 215);
    const uint32_t hpFg = RGBA(220, 60, 60, 245);
    const uint32_t mpFg = RGBA(70, 150, 255, 245);

    DrawBar2D(x0, y0, bw, bh, hpFrac, back, hpFg);
    DrawBar2D(x0, y0 + bh + gap, bw, bh, willFrac, back, mpFg);
}
// --- Shard tile anchor from world XY (matches server: Cell = res*mps) ---

struct TerrainCfg;
static bool sampleHeightAt(const TerrainCfg& cfg, float wx, float wz, float& outY);

static void DrawNameplates(const NetState& st, const float* view, const float* proj,
    uint16_t scrW, uint16_t scrH, const TerrainCfg& tcfg,
    bool snapToTerrain)
{
    const uint32_t myId = st.my_id.load();
    const float bw = 80.0f, bh = 6.0f, padY = 22.0f;
    const uint32_t back = RGBA(18, 18, 18, 210), hpFg = RGBA(220, 60, 60, 245), mpFg = RGBA(70, 150, 255, 245);

    for (const auto& kv : st.ents) {
        const uint32_t id = kv.first;
        const MiniT& t = kv.second;

        // Hide my own bars
        if (id == myId) continue;

        // Skip projectiles by ID immediately
        if (isProjectileId(id)) continue;

        // (keeps existing isProjectileLike skip, but ID already handled)
        if (isProjectileLike(id, t)) continue;
        float headY = t.pz + kEyeFromCenter + 0.15f;

        // Clamp the bar baseline to terrain height at this world XY so it never renders under ground.
        float terrY;
        if (sampleHeightAt(tcfg, t.px, t.py, terrY)) {
            // Bars sit a bit above the head or at least above terrain + small pad.
            const float minBarY = terrY + 0.30f;
            if (headY < minBarY) headY = minBarY;
        }

        bx::Vec3 headWorld = { t.px, headY, t.py };
        float sx = 0.f, sy = 0.f;
        if (!WorldToScreen(headWorld, view, proj, float(scrW), float(scrH), sx, sy)) continue;

        const float x = sx - bw * 0.5f, y = sy - padY;
        DrawBar2D(x, y, bw, bh, float(t.hp) / 255.f, back, hpFg);
        DrawBar2D(x, y + bh + 2, bw, bh, float(t.will) / 255.f, back, mpFg);
    }
}

static void drawGridAt(float cx, float cz, int half = 120, float step = 5.0f) {
    for (int pass = 0; pass < 2; ++pass) {
        const bool xLines = (pass == 0); const uint32_t count = half * 2 + 1, verts = count * 2;
        if (bgfx::getAvailTransientVertexBuffer(verts, g_vlayout) < verts) return;
        bgfx::TransientVertexBuffer tvb; bgfx::allocTransientVertexBuffer(&tvb, verts, g_vlayout);
        PosOnly* v = reinterpret_cast<PosOnly*>(tvb.data);
        for (int i = -half; i <= half; ++i) {
            const float t = i * step;
            if (xLines) { v->x = -half * step; v->y = 0; v->z = t; ++v; v->x = half * step; v->y = 0; v->z = t; ++v; }
            else { v->x = t; v->y = 0; v->z = -half * step; ++v; v->x = t; v->y = 0; v->z = half * step; ++v; }
        }
        float M[16]; bx::mtxTranslate(M, cx, 0.0f, cz); float tint[4]; abgrToFloat4(xLines ? 0xff4040ffu : 0xff40ff40u, tint);
        const uint64_t state = BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A | BGFX_STATE_WRITE_Z | BGFX_STATE_PT_LINES | BGFX_STATE_DEPTH_TEST_LESS;
        bgfx::setTransform(M); bgfx::setVertexBuffer(0, &tvb); bgfx::setUniform(u_tint, tint); bgfx::setState(state); bgfx::submit(0, g_prog);
    }
}
static void drawEntityBox(const float* mtx, uint32_t colorABGR) {
    float tint[4]; abgrToFloat4(colorABGR, tint);
    const uint64_t state = BGFX_STATE_DEFAULT | BGFX_STATE_DEPTH_TEST_LESS;
    bgfx::setTransform(mtx); bgfx::setVertexBuffer(0, g_vbCube); bgfx::setIndexBuffer(g_ibCube);
    bgfx::setUniform(u_tint, tint); bgfx::setState(state); bgfx::submit(0, g_prog);
}

// ---------- Terrain ----------
struct TileKey { int x{}, y{}; bool operator==(const TileKey& o)const { return x == o.x && y == o.y; } };
struct TileKeyHash { size_t operator()(const TileKey& k) const noexcept { return (size_t(uint32_t(k.x)) << 1) ^ size_t(uint32_t(k.y) * 0x9e3779b1u); } };
struct TerrainCfg { std::string root = "Terrains"; int res = 4096; float mps = 1.0f; std::string pattern = "hm_{x}_{y}.raw"; float heightRange = 100.0f; float heightOffset = 0.0f; int stride = 16; };
static bool try_getenv(const char* name, std::string& out) {
#if defined(_WIN32)
    char* buf = nullptr; size_t len = 0; if (_dupenv_s(&buf, &len, name) == 0 && buf) { out.assign(buf); free(buf); return true; } return false;
#else
    if (const char* v = std::getenv(name)) { out.assign(v); return true; } return false;
#endif
}
static bool g_flipRows = false;
static bool parseXYFromStemPatterned(const TerrainCfg& cfg, const std::string& stem, int& x, int& y) {
    { std::regex re(R"(.*?x(-?\d+)[\-_]?y(-?\d+).*)", std::regex::icase); std::smatch m; if (std::regex_match(stem, m, re)) { x = std::stoi(m[1]); y = std::stoi(m[2]); return true; } }
    size_t px = cfg.pattern.find("{x}"); size_t py = cfg.pattern.find("{y}");
    if (px != std::string::npos && py != std::string::npos) {
        bool firstIsX = px < py; std::regex re(R"(.*?(-?\d+)[^0-9]+(-?\d+).*)"); std::smatch m;
        if (std::regex_match(stem, m, re)) { int a = std::stoi(m[1]), b = std::stoi(m[2]); if (firstIsX) { x = a; y = b; } else { y = a; x = b; } return true; }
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
static std::string formatPattern(std::string s, int x, int y) { auto repl = [&](const char* key, std::string v) { size_t p = s.find(key); if (p != std::string::npos) s.replace(p, std::strlen(key), v); }; repl("{x}", std::to_string(x)); repl("{y}", std::to_string(y)); return (std::filesystem::path(s)).string(); }
static std::vector<TileKey> scanTiles(const TerrainCfg& cfg) {
    namespace fs = std::filesystem; std::vector<TileKey> out; std::unordered_set<long long> seen;
    if (!fs::exists(cfg.root)) return out;
    auto make = [&](int x, int y) { long long kk = ((long long)x << 32) ^ (unsigned long long)y; if (seen.insert(kk).second) out.push_back({ x,y }); };
    for (auto& e : fs::directory_iterator(cfg.root)) {
        if (!e.is_regular_file()) continue; auto p = e.path();
        const bool accept = !p.has_extension() || p.extension() == ".raw" || p.extension() == ".r32" || p.extension() == ".bin" || p.extension() == ".png";
        if (!accept) continue; int x = 0, y = 0; if (parseXYFromStemPatterned(cfg, p.stem().string(), x, y)) make(x, y);
    }
    std::sort(out.begin(), out.end(), [](const TileKey& a, const TileKey& b) { if (a.y != b.y) return a.y < b.y; return a.x < b.x; });
    return out;
}
struct FloatTile { int W = 0, H = 0; float mps = 1.0f; float originX = 0, originY = 0; std::vector<float> h; };
static std::optional<FloatTile> loadRAW32(const TerrainCfg& cfg, const TileKey& k, const std::filesystem::path& file) {
    std::ifstream f(file, std::ios::binary); if (!f.good()) return std::nullopt;
    const size_t need = size_t(cfg.res) * size_t(cfg.res) * sizeof(float); f.seekg(0, std::ios::end); const auto sz = f.tellg(); f.seekg(0, std::ios::beg);
    if (sz < 0 || size_t(sz) != need) return std::nullopt;
    FloatTile t; t.W = cfg.res; t.H = cfg.res; t.mps = cfg.mps; t.h.resize(size_t(t.W) * size_t(t.H));
    if (!f.read(reinterpret_cast<char*>(t.h.data()), need)) return std::nullopt;
    t.originX = float(k.x) * float(t.W) * t.mps; t.originY = float(k.y) * float(t.H) * t.mps;
    spdlog::info("[terrain] RAW32 loaded '{}' ({}x{})", file.string(), t.W, t.H); return t;
}
struct TerrainV { float x, y, z, nx, ny, nz, u, v; static void layout(bgfx::VertexLayout& L) { L.begin().add(bgfx::Attrib::Position, 3, bgfx::AttribType::Float).add(bgfx::Attrib::Normal, 3, bgfx::AttribType::Float, true, false).add(bgfx::Attrib::TexCoord0, 2, bgfx::AttribType::Float).end(); } };
static bgfx::VertexLayout       g_terrainLayout;
static bgfx::ProgramHandle      g_terrainProg = BGFX_INVALID_HANDLE;
static bgfx::UniformHandle      u_terrainParams = BGFX_INVALID_HANDLE;
static bgfx::UniformHandle      u_mvpTerrain = BGFX_INVALID_HANDLE; // explicit for raw HLSL
static bgfx::UniformHandle      s_diffuse = BGFX_INVALID_HANDLE;
static bgfx::UniformHandle      s_normal = BGFX_INVALID_HANDLE;
static bgfx::TextureHandle      g_texDiffuse = BGFX_INVALID_HANDLE;
static bgfx::TextureHandle      g_texNormal = BGFX_INVALID_HANDLE;
static inline void ComputeTileAnchor(const TerrainCfg& cfg, float wx, float wz, float& outAx, float& outAz) {
    const float cell = float(cfg.res) * cfg.mps;         // tile size in meters
    const int   ix = (int)std::floor(wx / cell);
    const int   iz = (int)std::floor(wz / cell);
    outAx = ix * cell;
    outAz = iz * cell;
}
// NEW: global bounds across all tiles
struct TerrainBounds {
    bool  ready{ false };
    float minX{ 0 }, minZ{ 0 }, maxX{ 0 }, maxZ{ 0 };
    float sizeX{ 0 }, sizeZ{ 0 };
};
static TerrainBounds g_tb;

static bgfx::ProgramHandle makeTerrainProgram() {
    auto v = loadShader("vs_terrain.bin"); auto f = loadShader("fs_terrain.bin");
    if (!bgfx::isValid(v) || !bgfx::isValid(f)) { spdlog::critical("[terrain] missing vs_terrain.bin/fs_terrain.bin beside the exe."); return BGFX_INVALID_HANDLE; }
    return bgfx::createProgram(v, f, true);
}
static bgfx::TextureHandle createTextureRGBA8(const uint8_t* rgba, int w, int h) {
    const bgfx::Memory* mem = bgfx::copy(rgba, uint32_t(w * h * 4)); return bgfx::createTexture2D((uint16_t)w, (uint16_t)h, false, 1, bgfx::TextureFormat::RGBA8, 0, mem);
}
static bgfx::TextureHandle loadTextureFromBytes(const std::vector<uint8_t>& bytes, const char* dbgName) {
    int w = 0, h = 0, n = 0; stbi_uc* data = stbi_load_from_memory(bytes.data(), (int)bytes.size(), &w, &h, &n, 4);
    if (!data) { spdlog::error("[terrain] stbi_load failed for {} (size={})", dbgName, bytes.size()); return BGFX_INVALID_HANDLE; }
    bgfx::TextureHandle t = createTextureRGBA8(data, w, h); stbi_image_free(data);
    if (!bgfx::isValid(t)) spdlog::error("[terrain] createTexture failed for {}", dbgName);
    else spdlog::info("[terrain] texture {} loaded ({}x{} RGBA8)", dbgName, w, h);
    return t;
}
struct TerrainMesh { bgfx::VertexBufferHandle vbh = BGFX_INVALID_HANDLE; bgfx::IndexBufferHandle ibh = BGFX_INVALID_HANDLE; uint32_t numIdx = 0; };
struct LoadedTile { TileKey key; FloatTile tile; };
static std::vector<LoadedTile> g_tiles;

// NEW: compute global terrain bounds once tiles are loaded
static void computeTerrainBounds()
{
    if (g_tiles.empty()) { g_tb = TerrainBounds{}; return; }

    float minX = std::numeric_limits<float>::max();
    float minZ = std::numeric_limits<float>::max();
    float maxX = -std::numeric_limits<float>::max();
    float maxZ = -std::numeric_limits<float>::max();

    for (const auto& lt : g_tiles) {
        const FloatTile& ft = lt.tile;
        const float x0 = ft.originX;
        const float z0 = ft.originY;
        const float x1 = x0 + ft.W * ft.mps;
        const float z1 = z0 + ft.H * ft.mps;
        if (x0 < minX) minX = x0;
        if (z0 < minZ) minZ = z0;
        if (x1 > maxX) maxX = x1;
        if (z1 > maxZ) maxZ = z1;
    }

    g_tb.minX = minX; g_tb.minZ = minZ; g_tb.maxX = maxX; g_tb.maxZ = maxZ;
    g_tb.sizeX = std::max(1e-3f, maxX - minX);
    g_tb.sizeZ = std::max(1e-3f, maxZ - minZ);
    g_tb.ready = true;

    spdlog::info("[terrain] world bounds: X[{},{}] Z[{},{}] size=({}, {})",
        g_tb.minX, g_tb.maxX, g_tb.minZ, g_tb.maxZ, g_tb.sizeX, g_tb.sizeZ);
}

static inline void ClampEyeAboveTerrain(const TerrainCfg& cfg,
    const bx::Vec3& anchor,
    bx::Vec3& eye)
{
    float terrY;
    if (sampleHeightAt(cfg, eye.x, eye.z, terrY)) {
        const float minClear = 0.8f; // tweak: clearance in meters
        // also ensure eye isn't below the anchor by a tiny epsilon
        const float minEyeY = std::max(terrY + minClear, anchor.y + 0.05f);
        if (eye.y < minEyeY) eye.y = minEyeY;
    }
}


// Bilinear sample of terrain height at world (wx, wz).
// Returns true on success and writes the sampled height to outY.
static bool sampleHeightAt(const TerrainCfg& cfg, float wx, float wz, float& outY)
{
    if (g_tiles.empty()) return false;

    const float tileW = cfg.res * cfg.mps;
    const int tx = (int)std::floor(wx / tileW);
    const int ty = (int)std::floor(wz / tileW);

    const LoadedTile* lt = nullptr;
    for (const auto& t : g_tiles) if (t.key.x == tx && t.key.y == ty) { lt = &t; break; }
    if (!lt) return false;

    const FloatTile& ft = lt->tile;
    const float lx = (wx - ft.originX) / ft.mps;
    const float lz = (wz - ft.originY) / ft.mps;

    // Clamp to the last valid cell so x1/z1 are in range.
    int x0 = std::clamp((int)std::floor(lx), 0, ft.W - 2);
    int z0 = std::clamp((int)std::floor(lz), 0, ft.H - 2);
    const int x1 = x0 + 1, z1 = z0 + 1;

    auto H = [&](int x, int z) {
        const int rz = g_flipRows ? (ft.H - 1 - z) : z;
        return ft.h[(size_t)rz * (size_t)ft.W + (size_t)x];
        };

    const float txf = std::clamp(lx - (float)x0, 0.0f, 1.0f);
    const float tzf = std::clamp(lz - (float)z0, 0.0f, 1.0f);

    const float h00 = H(x0, z0), h10 = H(x1, z0), h01 = H(x0, z1), h11 = H(x1, z1);
    outY = (h00 + (h10 - h00) * txf) + ((h01 + (h11 - h01) * txf) - (h00 + (h10 - h00) * txf)) * tzf;
    return true;
}


static inline float H_at(const FloatTile& t, int x, int z) {
    x = std::clamp(x, 0, t.W - 1); z = std::clamp(z, 0, t.H - 1);
    int rz = g_flipRows ? (t.H - 1 - z) : z; return t.h[size_t(rz) * size_t(t.W) + size_t(x)];
}
static std::optional<TerrainMesh> buildMesh(const FloatTile& t, int stride, bool flipWinding) {
    if (stride < 1) stride = 1;
    const int VX = 1 + (t.W - 1) / stride, VZ = 1 + (t.H - 1) / stride;
    if (VX < 2 || VZ < 2) return std::nullopt;
    std::vector<TerrainV> verts; verts.reserve(size_t(VX) * size_t(VZ));

    const float dx = float(stride) * t.mps, dz = float(stride) * t.mps;
    const float uvScaleFallback = 1.0f / 8.0f; // legacy tiling if bounds not ready

    for (int j = 0; j < VZ; ++j) {
        int y = j * stride; for (int i = 0; i < VX; ++i) {
            int x = i * stride;
            const float wx = t.originX + x * t.mps, wz = t.originY + y * t.mps;
            const float hC = H_at(t, x, y), hL = H_at(t, x - stride, y), hR = H_at(t, x + stride, y), hD = H_at(t, x, y - stride), hU = H_at(t, x, y + stride);
            const float dhdx = (hR - hL) / (2.0f * dx), dhdz = (hU - hD) / (2.0f * dz); bx::Vec3 n = bx::normalize(bx::Vec3(-dhdx, 1.0f, -dhdz));

            // NEW: UVs normalized across the entire terrain bounds so a single 0..1 covers 4096x4096 world.
            float u = wx, v = wz;
            if (g_tb.ready) {
                u = (wx - g_tb.minX) / g_tb.sizeX;
                v = (wz - g_tb.minZ) / g_tb.sizeZ;
            }
            else {
                u = wx * uvScaleFallback;
                v = wz * uvScaleFallback;
            }
            verts.push_back(TerrainV{ wx,hC,wz, n.x,n.y,n.z, u, v });
        }
    }
    const int quadsX = VX - 1, quadsZ = VZ - 1; std::vector<uint32_t> inds; inds.reserve(size_t(quadsX) * size_t(quadsZ) * 6);
    for (int z = 0; z < quadsZ; ++z) for (int x = 0; x < quadsX; ++x) {
        uint32_t v0 = uint32_t(z * VX + x), v1 = v0 + 1, v2 = v0 + VX, v3 = v2 + 1;
        if (!flipWinding) { inds.push_back(v0); inds.push_back(v1); inds.push_back(v2); inds.push_back(v1); inds.push_back(v3); inds.push_back(v2); }
        else { inds.push_back(v0); inds.push_back(v2); inds.push_back(v1); inds.push_back(v1); inds.push_back(v2); inds.push_back(v3); }
    }
    TerrainMesh m{}; const bgfx::Memory* vb = bgfx::copy(verts.data(), (uint32_t)(verts.size() * sizeof(TerrainV)));
    const bgfx::Memory* ib = bgfx::copy(inds.data(), (uint32_t)(inds.size() * sizeof(uint32_t)));
    m.vbh = bgfx::createVertexBuffer(vb, g_terrainLayout); m.ibh = bgfx::createIndexBuffer(ib, BGFX_BUFFER_INDEX32); m.numIdx = (uint32_t)inds.size(); return m;
}
static std::vector<TerrainMesh> loadAllTerrainMeshes(const TerrainCfg& cfg, bool flipWinding) {
    using namespace std::filesystem; std::vector<TerrainMesh> meshes; g_tiles.clear();
    auto keys = scanTiles(cfg); if (keys.empty()) { spdlog::warn("[terrain] no tiles found under '{}'", cfg.root); return meshes; }

    // First pass: load all tiles into g_tiles
    for (const auto& k : keys) {
        path base = path(cfg.root) / formatPattern(cfg.pattern, k.x, k.y); std::optional<FloatTile> ft;
        if (!ft) { std::ifstream f(base, std::ios::binary); if (f.good()) ft = loadRAW32(cfg, k, base); }
        if (!ft) { for (auto ext : { ".raw",".r32",".bin" }) { path p = base; p += ext; std::ifstream f(p, std::ios::binary); if (f.good()) { ft = loadRAW32(cfg, k, p); if (ft) break; } } }
        if (!ft) { spdlog::warn("[terrain] skip tile {},{} (no compatible file)", k.x, k.y); continue; }
        g_tiles.push_back(LoadedTile{ k, *ft });
    }

    // Compute global bounds across all loaded tiles
    computeTerrainBounds();

    // Second pass: build meshes with normalized UVs
    for (const auto& lt : g_tiles) {
        const FloatTile& ft = lt.tile;
        if (auto mesh = buildMesh(ft, cfg.stride, flipWinding)) {
            meshes.push_back(*mesh);
            const int vx = 1 + ((ft.W - 1) / cfg.stride), vz = 1 + ((ft.H - 1) / cfg.stride);
            spdlog::info("[terrain] built mesh {}x{} (stride {}) -> verts~{}, tris~{}",
                ft.W, ft.H, cfg.stride, vx * vz, (vx - 1) * (vz - 1) * 2);
        }
    }
    spdlog::info("[terrain] total meshes: {}", meshes.size()); return meshes;
}

enum class CullMode { Off, CullCW, CullCCW };
static void drawTerrain(const std::vector<TerrainMesh>& meshes, CullMode cm, const float* viewProj) {
    if (meshes.empty() || !bgfx::isValid(g_terrainProg)) return;

    uint64_t state = BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A | BGFX_STATE_WRITE_Z | BGFX_STATE_DEPTH_TEST_LESS;
    if (cm == CullMode::CullCW)  state |= BGFX_STATE_CULL_CW;
    if (cm == CullMode::CullCCW) state |= BGFX_STATE_CULL_CCW;

    // Clamp edges so we don't wrap past 0..1 when sampling the single-span terrain
    const uint32_t sampClamp = BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP;
    if (bgfx::isValid(s_diffuse) && bgfx::isValid(g_texDiffuse)) bgfx::setTexture(0, s_diffuse, g_texDiffuse, sampClamp);
    if (bgfx::isValid(s_normal) && bgfx::isValid(g_texNormal))  bgfx::setTexture(1, s_normal, g_texNormal, sampClamp);

    float I[16]; bx::mtxIdentity(I);
    const float params[4] = { 1.0f / 8.0f, 1.0f / 128.0f, 0.0f, 0.0f }; // detail, macro (left for shader variants)

    for (const auto& m : meshes) {
        if (!bgfx::isValid(m.vbh) || !bgfx::isValid(m.ibh)) continue;

        bgfx::setTransform(I);                      // model = identity (world-space verts)
        if (bgfx::isValid(u_mvpTerrain))     bgfx::setUniform(u_mvpTerrain, viewProj);
        if (bgfx::isValid(u_terrainParams))  bgfx::setUniform(u_terrainParams, params);

        bgfx::setVertexBuffer(0, m.vbh);
        bgfx::setIndexBuffer(m.ibh, 0, m.numIdx);
        bgfx::setState(state);
        bgfx::submit(0, g_terrainProg);
    }
}

static bool AddPrimitive_Skinned(const tinygltf::Model& m, const tinygltf::Primitive& p, uint32_t /*skinIndex*/)
{
    auto need = [&](const char* k) { return p.attributes.find(k) != p.attributes.end(); };
    if (!need("POSITION") || !need("NORMAL") || !need("TEXCOORD_0") || !need("JOINTS_0") || !need("WEIGHTS_0"))
        return false;

    const auto& aPos = m.accessors.at(p.attributes.at("POSITION"));
    const auto& aNrm = m.accessors.at(p.attributes.at("NORMAL"));
    const auto& aUv = m.accessors.at(p.attributes.at("TEXCOORD_0"));
    const auto& aJ = m.accessors.at(p.attributes.at("JOINTS_0"));
    const auto& aW = m.accessors.at(p.attributes.at("WEIGHTS_0"));
    const size_t n = aPos.count;
    if (aNrm.count != n || aUv.count != n || aJ.count != n || aW.count != n) return false;

    size_t sp, sn, su, sj, sw;
    const uint8_t* pPos = AccessorPtr(m, aPos, sp);
    const uint8_t* pNrm = AccessorPtr(m, aNrm, sn);
    const uint8_t* pUv = AccessorPtr(m, aUv, su);
    const uint8_t* pJnt = AccessorPtr(m, aJ, sj);
    const uint8_t* pWgt = AccessorPtr(m, aW, sw);

    std::vector<SkinnedV> verts(n);

    auto rdF3 = [&](const uint8_t* p, size_t s, size_t i, float out[3]) {
        std::memcpy(out, p + i * s, sizeof(float) * 3);
        };
    auto rdF2 = [&](const uint8_t* p, size_t s, size_t i, float out[2]) {
        std::memcpy(out, p + i * s, sizeof(float) * 2);
        };

    for (size_t i = 0; i < n; ++i) {
        float P[3], N[3], UV[2];
        rdF3(pPos, sp, i, P);
        rdF3(pNrm, sn, i, N);
        rdF2(pUv, su, i, UV);

        uint8_t Jx = 0, Jy = 0, Jz = 0, Jw = 0;
        // JOINTS_0
        if (aJ.componentType == TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE) {
            const uint8_t* v = pJnt + i * sj;
            Jx = v[0]; Jy = v[1]; Jz = v[2]; Jw = v[3];
        }
        else if (aJ.componentType == TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT) {
            const uint16_t* v = reinterpret_cast<const uint16_t*>(pJnt + i * sj);
            Jx = (uint8_t)bx::min<uint16_t>(v[0], 255);
            Jy = (uint8_t)bx::min<uint16_t>(v[1], 255);
            Jz = (uint8_t)bx::min<uint16_t>(v[2], 255);
            Jw = (uint8_t)bx::min<uint16_t>(v[3], 255);
        }
        else return false;

        // WEIGHTS_0 → UNORM8
        uint8_t Wx = 0, Wy = 0, Wz = 0, Ww = 0;
        if (aW.componentType == TINYGLTF_COMPONENT_TYPE_FLOAT) {
            const float* v = reinterpret_cast<const float*>(pWgt + i * sw);
            float sum = v[0] + v[1] + v[2] + v[3]; if (sum < 1e-6f) sum = 1.0f;
            Wx = (uint8_t)bx::clamp(int(v[0] / sum * 255.f + 0.5f), 0, 255);
            Wy = (uint8_t)bx::clamp(int(v[1] / sum * 255.f + 0.5f), 0, 255);
            Wz = (uint8_t)bx::clamp(int(v[2] / sum * 255.f + 0.5f), 0, 255);
            Ww = (uint8_t)bx::clamp(int(v[3] / sum * 255.f + 0.5f), 0, 255);
        }
        else if (aW.componentType == TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE) {
            const uint8_t* v = pWgt + i * sw; Wx = v[0]; Wy = v[1]; Wz = v[2]; Ww = v[3];
        }
        else if (aW.componentType == TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT) {
            const uint16_t* v = reinterpret_cast<const uint16_t*>(pWgt + i * sw);
            Wx = (uint8_t)bx::min<uint16_t>((v[0] >> 8), 255);
            Wy = (uint8_t)bx::min<uint16_t>((v[1] >> 8), 255);
            Wz = (uint8_t)bx::min<uint16_t>((v[2] >> 8), 255);
            Ww = (uint8_t)bx::min<uint16_t>((v[3] >> 8), 255);
        }
        else return false;

        verts[i] = { P[0],P[1],P[2], N[0],N[1],N[2], UV[0],UV[1], Jx,Jy,Jz,Jw, Wx,Wy,Wz,Ww };
    }

    // Indices
    std::vector<uint32_t> idx;
    if (p.indices >= 0) {
        const tinygltf::Accessor& ia = m.accessors[p.indices];
        if (ia.count == 0 || ia.bufferView < 0) return false;
        const tinygltf::BufferView& ibv = m.bufferViews[ia.bufferView];
        const tinygltf::Buffer& ibf = m.buffers[ibv.buffer];
        const size_t base = (size_t)ibv.byteOffset + (size_t)ia.byteOffset;
        const uint8_t* src = ibf.data.data() + base;

        idx.resize((size_t)ia.count);
        switch (ia.componentType) {
        case TINYGLTF_COMPONENT_TYPE_UNSIGNED_INT: {
            std::memcpy(idx.data(), src, sizeof(uint32_t) * (size_t)ia.count);
        } break;
        case TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT: {
            const uint16_t* p16 = reinterpret_cast<const uint16_t*>(src);
            for (size_t i = 0; i < (size_t)ia.count; ++i) idx[i] = (uint32_t)p16[i];
        } break;
        case TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE: {
            const uint8_t* p8 = src;
            for (size_t i = 0; i < (size_t)ia.count; ++i) idx[i] = (uint32_t)p8[i];
        } break;
        default: return false;
        }
    }
    else {
        if (n < 3) return false;
        idx.resize(n);
        for (uint32_t i = 0; i < (uint32_t)n; ++i) idx[i] = i;
    }

    // Submit buffers
    const bgfx::Memory* vbmem = bgfx::copy(verts.data(), (uint32_t)(verts.size() * sizeof(SkinnedV)));
    const bgfx::Memory* ibmem = bgfx::copy(idx.data(), (uint32_t)(idx.size() * sizeof(uint32_t)));
    bgfx::VertexBufferHandle vbh = bgfx::createVertexBuffer(vbmem, g_skinLayout);
    bgfx::IndexBufferHandle  ibh = bgfx::createIndexBuffer(ibmem, BGFX_BUFFER_INDEX32);
    if (!bgfx::isValid(vbh) || !bgfx::isValid(ibh)) return false;

    g_superSkinned.push_back({ vbh, ibh, (uint32_t)idx.size(), 0 });
    return true;
}


// ====== GLTF (rigid fallback) ======
static bool AddPrimitive_PosOnly(const tinygltf::Model& m, const tinygltf::Primitive& p)
{
    auto it = p.attributes.find("POSITION");
    if (it == p.attributes.end()) { spdlog::warn("[glb] primitive missing POSITION"); return false; }
    const tinygltf::Accessor& posAcc = m.accessors[it->second];
    if (posAcc.type != TINYGLTF_TYPE_VEC3 || posAcc.componentType != TINYGLTF_COMPONENT_TYPE_FLOAT) {
        spdlog::warn("[glb] POSITION not VEC3/FLOAT"); return false;
    }
    if (posAcc.count == 0 || posAcc.bufferView < 0) return false;
    const tinygltf::BufferView& posBV = m.bufferViews[posAcc.bufferView];
    if (posBV.buffer < 0 || (size_t)posBV.buffer >= m.buffers.size()) return false;
    const tinygltf::Buffer& posBuf = m.buffers[posBV.buffer];
    const size_t posStride = posBV.byteStride ? posBV.byteStride : sizeof(float) * 3;
    const size_t posBase = (size_t)posBV.byteOffset + (size_t)posAcc.byteOffset;
    const size_t posNeed = posBase + posStride * (size_t)posAcc.count;
    if (posNeed > posBuf.data.size()) return false;
    const uint8_t* posSrc = posBuf.data.data() + posBase;

    const uint32_t numVerts = (uint32_t)posAcc.count;
    if (numVerts == 0 || numVerts > 2'000'000) return false;
    std::vector<PosOnly> verts(numVerts);
    for (uint32_t i = 0; i < numVerts; ++i) {
        std::memcpy(&verts[i], posSrc + (size_t)i * posStride, sizeof(PosOnly));
    }

    std::vector<uint32_t> idx;
    if (p.indices >= 0) {
        const tinygltf::Accessor& ia = m.accessors[p.indices];
        if (ia.count == 0 || ia.bufferView < 0) return false;
        const tinygltf::BufferView& ibv = m.bufferViews[ia.bufferView];
        if (ibv.buffer < 0 || (size_t)ibv.buffer >= m.buffers.size()) return false;
        const tinygltf::Buffer& ibuf = m.buffers[ibv.buffer];
        const size_t iBase = (size_t)ibv.byteOffset + (size_t)ia.byteOffset;
        const uint8_t* isrc = ibuf.data.data() + iBase;

        idx.resize((size_t)ia.count);
        switch (ia.componentType) {
        case TINYGLTF_COMPONENT_TYPE_UNSIGNED_INT: {
            const size_t need = iBase + sizeof(uint32_t) * (size_t)ia.count;
            if (need > ibuf.data.size()) return false;
            std::memcpy(idx.data(), isrc, sizeof(uint32_t) * (size_t)ia.count);
        } break;
        case TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT: {
            const size_t need = iBase + sizeof(uint16_t) * (size_t)ia.count;
            if (need > ibuf.data.size()) return false;
            const uint16_t* p16 = reinterpret_cast<const uint16_t*>(isrc);
            for (size_t i = 0; i < (size_t)ia.count; ++i) idx[i] = (uint32_t)p16[i];
        } break;
        case TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE: {
            const size_t need = iBase + sizeof(uint8_t) * (size_t)ia.count;
            if (need > ibuf.data.size()) return false;
            const uint8_t* p8 = isrc;
            for (size_t i = 0; i < (size_t)ia.count; ++i) idx[i] = (uint32_t)p8[i];
        } break;
        default: return false;
        }
    }
    else {
        if (numVerts < 3) return false;
        idx.resize(numVerts);
        for (uint32_t i = 0; i < numVerts; ++i) idx[i] = i;
    }

    const bgfx::Memory* vbmem = bgfx::copy(verts.data(), (uint32_t)(verts.size() * sizeof(PosOnly)));
    const bgfx::Memory* ibmem = bgfx::copy(idx.data(), (uint32_t)(idx.size() * sizeof(uint32_t)));
    bgfx::VertexBufferHandle vbh = bgfx::createVertexBuffer(vbmem, g_vlayout);
    bgfx::IndexBufferHandle  ibh = bgfx::createIndexBuffer(ibmem, BGFX_BUFFER_INDEX32);
    if (!bgfx::isValid(vbh) || !bgfx::isValid(ibh)) return false;

    g_superhuman.push_back({ vbh, ibh, (uint32_t)idx.size() });
    return true;
}
static bool BuildSuperhumanFromGLB(const std::vector<uint8_t>& glb)
{
    if (glb.size() < 12 || std::memcmp(glb.data(), "glTF", 4) != 0) {
        spdlog::error("[glb] not a GLB (missing 'glTF' magic), size={}", glb.size());
        return false;
    }
    tinygltf::TinyGLTF loader; tinygltf::Model model; std::string err, warn;
    bool ok = loader.LoadBinaryFromMemory(&model, &err, &warn, glb.data(), (unsigned)glb.size(), "", 0);
    if (!warn.empty()) spdlog::warn("[glb] {}", warn);
    if (!ok) { spdlog::error("[glb] parse failed: {}", err); return false; }

    // Try SKINNED first
    SkinnedV::layout(g_skinLayout);
    size_t addedSkinned = 0;
    for (const auto& mesh : model.meshes) {
        for (const auto& prim : mesh.primitives) {
            auto has = [&](const char* k) { return prim.attributes.find(k) != prim.attributes.end(); };
            if (has("POSITION") && has("NORMAL") && has("TEXCOORD_0") && has("JOINTS_0") && has("WEIGHTS_0")) {
                if (AddPrimitive_Skinned(model, prim, /*skinIndex*/0)) ++addedSkinned;
            }
        }
    }
    if (addedSkinned > 0) {
        spdlog::info("[glb] SKINNED built {} primitive(s).", addedSkinned);
        return true;
    }

    // Fallback: RIGID pos-only
    PosOnly::layout(g_vlayout);
    size_t addedRigid = 0;
    for (const auto& mesh : model.meshes)
        for (const auto& prim : mesh.primitives)
            if (AddPrimitive_PosOnly(model, prim)) ++addedRigid;

    spdlog::info("[glb] RIGID built {} primitive(s).", addedRigid);
    return addedRigid > 0;
}


// ====== SKINNED (bind-pose) ======
static void BuildBindPosePalette(std::vector<float>& out,
    const std::vector<NodeTRS>& nodes,
    const std::vector<int>& joints,
    const std::vector<float>& invBind)
{
    const uint32_t J = (uint32_t)joints.size();
    out.resize(J * 16, 0.0f);

    // local matrices
    std::vector<float> local(nodes.size() * 16, 0.0f);
    for (size_t i = 0; i < nodes.size(); ++i) {
        float S[16], R[16], T[16], SR[16], M[16];
        if (nodes[i].hasMtx) {
            std::memcpy(M, nodes[i].M, sizeof(M));
        }
        else {
            bx::mtxScale(S, nodes[i].s[0], nodes[i].s[1], nodes[i].s[2]);
            quatToMtx(R, nodes[i].q);
            bx::mtxTranslate(T, nodes[i].t[0], nodes[i].t[1], nodes[i].t[2]);
            bx::mtxMul(SR, R, S);     // SR = R * S
            bx::mtxMul(M, SR, T);     // M  = SR * T
        }
        std::memcpy(&local[i * 16], M, sizeof(M));
    }

    // world matrices W = P * L
    std::vector<float> world(nodes.size() * 16, 0.0f);
    for (size_t i = 0; i < nodes.size(); ++i) {
        int p = nodes[i].parent;
        if (p >= 0) bx::mtxMul(&world[i * 16], &world[(size_t)p * 16], &local[i * 16]);
        else        std::memcpy(&world[i * 16], &local[i * 16], 16 * sizeof(float));
    }

    // palette[j] = world[jointNode] * inverseBind[j]
    for (uint32_t j = 0; j < J; ++j) {
        const int nodeIdx = joints[j];
        bx::mtxMul(&out[(size_t)j * 16], &world[(size_t)nodeIdx * 16], &invBind[(size_t)j * 16]);
    }
}

// ---- safe joint upload helper ----
static void UploadOzzPaletteToBgfx()
{
    const ozz::math::Float4x4* M_ozz = gAnimPlayer.palette();
    int J = gAnimPlayer.paletteSize();
    const int Jmax = std::min((int)kMaxJoints, (int)gRigPkg.rig.numJoints());

    if (J <= 0 || !M_ozz) {
        // No ozz pose yet -> T-POSE (identity skin matrices)
        if (Jmax <= 0) return;
        std::vector<float> A(std::min(Jmax, 48) * 16), B(std::max(0, Jmax - 48) * 16);
        float I[16]; bx::mtxIdentity(I);
        for (int j = 0; j < Jmax; ++j) {
            float* dst = (j < 48) ? (A.data() + j * 16) : (B.data() + (j - 48) * 16);
            std::memcpy(dst, I, sizeof(I));
        }
        if (int nA = std::min(Jmax, 48); nA > 0 && bgfx::isValid(u_jointA)) bgfx::setUniform(u_jointA, A.data(), (uint16_t)nA);
        if (int nB = std::max(0, Jmax - 48); nB > 0 && bgfx::isValid(u_jointB)) bgfx::setUniform(u_jointB, B.data(), (uint16_t)std::min(nB, 16));
        return;
    }

    // Have ozz pose. If invBind not built yet, still draw T-POSE (identity).
    if ((int)g_invBindF16.size() < Jmax) {
        std::vector<float> A(std::min(J, 48) * 16), B(std::max(0, J - 48) * 16);
        float I[16]; bx::mtxIdentity(I);
        for (int j = 0; j < J; ++j) {
            float* dst = (j < 48) ? (A.data() + j * 16) : (B.data() + (j - 48) * 16);
            std::memcpy(dst, I, sizeof(I));
        }
        if (int nA = std::min(J, 48); nA > 0 && bgfx::isValid(u_jointA)) bgfx::setUniform(u_jointA, A.data(), (uint16_t)nA);
        if (int nB = std::max(0, J - 48); nB > 0 && bgfx::isValid(u_jointB)) bgfx::setUniform(u_jointB, B.data(), (uint16_t)std::min(nB, 16));
        spdlog::warn("[ozz] invBindF16 not ready ({}), uploaded identity palette.", (int)g_invBindF16.size());
        return;
    }

    // Normal path: upload R = M * invBind.
    const int Juse = std::min(J, Jmax);
    std::vector<float> A(std::min(Juse, 48) * 16), B(std::max(0, Juse - 48) * 16);
    float Mj[16], R[16];
    for (int j = 0; j < Juse; ++j) {
        OzzToF16(M_ozz[j], Mj);
        MulF16(R, Mj, g_invBindF16[j].data()); // R = M * invBind
        float* dst = (j < 48) ? (A.data() + j * 16) : (B.data() + (j - 48) * 16);
        std::memcpy(dst, R, sizeof(R));
    }
    if (int nA = std::min(Juse, 48); nA > 0 && bgfx::isValid(u_jointA)) bgfx::setUniform(u_jointA, A.data(), (uint16_t)nA);
    if (int nB = std::max(0, Juse - 48); nB > 0 && bgfx::isValid(u_jointB)) bgfx::setUniform(u_jointB, B.data(), (uint16_t)std::min(nB, 16));
}

static void drawSuperhumanSkinned(const float* model, const float* view, const float* proj, uint32_t colorABGR)
{
    if (g_superSkinned.empty() || !bgfx::isValid(g_skinProg)) return;

    // bgfx will build u_modelViewProj from setTransform + setViewTransform you did earlier
    float tint[4]; abgrToFloat4(colorABGR, tint);
    const uint64_t state = BGFX_STATE_DEFAULT | BGFX_STATE_DEPTH_TEST_LESS;

    for (const auto& p : g_superSkinned) {
        if (!bgfx::isValid(p.vbh) || !bgfx::isValid(p.ibh)) continue;

        bgfx::setTransform(model);           // <-- put model matrix here
        // (view/proj already set with bgfx::setViewTransform(0, view, proj) in your frame loop)

        bgfx::setVertexBuffer(0, p.vbh);
        bgfx::setIndexBuffer(p.ibh, 0, p.numIdx);

        UploadOzzPaletteToBgfx();            // sets u_jointA/u_jointB
        bgfx::setUniform(u_tint, tint);
        bgfx::setState(state);
        bgfx::submit(0, g_skinProg);
    }
}


static void drawSuperhuman(const float* mtx, uint32_t colorABGR)
{
    if (g_superhuman.empty()) { drawEntityBox(mtx, colorABGR); return; }
    float tint[4]; abgrToFloat4(colorABGR, tint);
    const uint64_t state = BGFX_STATE_DEFAULT | BGFX_STATE_DEPTH_TEST_LESS;
    for (const auto& p : g_superhuman) {
        if (!bgfx::isValid(p.vbh) || !bgfx::isValid(p.ibh)) continue;
        bgfx::setTransform(mtx);
        bgfx::setVertexBuffer(0, p.vbh);
        bgfx::setIndexBuffer(p.ibh, 0, p.numIdx);
        bgfx::setUniform(u_tint, tint);
        bgfx::setState(state);
        bgfx::submit(0, g_prog);
    }
}

// ---------- reconnect helper ----------
static bool Reconnect(NetState& st, const char* host, uint16_t port)
{
    if (g_shutting_down.load(std::memory_order_acquire)) return false;
    using clock = std::chrono::steady_clock;
    auto now = clock::now();

    if (st.reconnect_inflight.exchange(true)) return false;

    double sinceLast = std::chrono::duration<double>(now - st.last_reconnect).count();
    if (sinceLast < kMinReconnectGapS) { st.reconnect_inflight.store(false); return false; }

    st.last_reconnect = now;
    st.reconnect_attempts = std::min(st.reconnect_attempts + 1, 8);

    // stop workers before touching the handle
    g_tx.stop();
    g_rx.stop();                    // <<< add this

    if (st.h) {
        if (st.connected.load()) rift_client_disconnect(st.h);
        rift_client_destroy(st.h);
        st.h = nullptr;
    }
    st.connected.store(false);
    st.join_sent = false;
    st.my_id.store(0);
    st.ents.clear();

    RiftClientConfig cfg{}; cfg.event_callback = &OnClientEvent; cfg.user_data = &st;
    st.h = rift_client_create(&cfg);
    if (!st.h) { spdlog::critical("rift_client_create failed (reconnect)"); st.reconnect_inflight.store(false); return false; }
    if (rift_client_connect(st.h, host, port) != RIFT_SUCCESS) {
        spdlog::critical("connect failed to {}:{}", host, (unsigned)port);
        rift_client_destroy(st.h);
        st.h = nullptr;
        st.reconnect_inflight.store(false);
        return false;
    }

    for (int i = 0; i < 200 && !st.connected.load(); ++i) { (void)rift_client_poll(st.h, 5); std::this_thread::sleep_for(std::chrono::milliseconds(5)); }
    for (int i = 0; i < 200 && !st.connected.load(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(5));

    g_tx.start(st.h);
    g_rx.start(st.h);               // <<< fix: use st.h (not net.h)

    SendClientHello(st);
    if (st.hasSessionSid) { SendSessionToken(st.sessionSid); }

    auto t = clock::now();
    st.last_packet = st.last_snapshot = st.last_pong = t;
    st.lowSnapAccumS = 0.0;

    st.idle_overlay.store(true);
    st.awaiting_respawn.store(false);
    st.reconnect_inflight.store(false);
    return true;
}


static inline float yawFromVelocity(uint32_t id, const MiniT& t)
{
    auto it = g_track.find(id);
    if (it == g_track.end()) return t.yaw;

    // prev/cur are stored with your XZ mapping: {px, pz, py}
    const bx::Vec3& prev = it->second.prev;
    const float vx = t.px - prev.x;      // Δx
    const float vz = t.py - prev.z;      // Δz (note: prev.z held py)
    const float sp2 = vx * vx + vz * vz;
    if (sp2 < 1e-6f) return t.yaw;

    // yaw in your world is atan2(x, z) (consistent with your rotateY usage)
    return std::atan2(vx, vz);
}

// Parses "xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx" (braces and hyphens optional)
// into 16 bytes matching the Windows GUID struct memory layout:
// text:  00112233-4455-6677-8899-aabbccddeeff
// bytes: 33 22 11 00 55 44 77 66 88 99 aa bb cc dd ee ff
static std::array<uint8_t, 16> parseGuidStringToBytes(const std::string& in)
{
    auto hex = [](char c)->int {
        if (c >= '0' && c <= '9') return c - '0';
        c |= 0x20; // tolower
        if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
        return -1;
        };

    // 1) strip braces and hyphens
    std::string s; s.reserve(32);
    for (char c : in) {
        if (c == '{' || c == '}' || c == '-') continue;
        if (c == ' ') continue;
        s.push_back(c);
    }
    if (s.size() != 32) return {};

    // 2) validate hex
    for (char c : s) if (hex(c) < 0) return {};

    auto read_u32 = [&](int off)->uint32_t {
        uint32_t v = 0;
        for (int i = 0; i < 8; i++) v = (v << 4) | uint32_t(hex(s[off + i]));
        return v;
        };
    auto read_u16 = [&](int off)->uint16_t {
        uint16_t v = 0;
        for (int i = 0; i < 4; i++) v = (uint16_t)((v << 4) | uint16_t(hex(s[off + i])));
        return v;
        };
    auto read_u8 = [&](int off)->uint8_t {
        return (uint8_t)((hex(s[off]) << 4) | hex(s[off + 1]));
        };

    // 3) parse segments
    // segments are at 0..7, 8..11, 12..15, 16..19, 20..31
    uint32_t data1 = read_u32(0);
    uint16_t data2 = read_u16(8);
    uint16_t data3 = read_u16(12);
    // data4: 16 hex (8 bytes) starting at index 16
    uint8_t  d4[8];
    d4[0] = read_u8(16);
    d4[1] = read_u8(18);
    d4[2] = read_u8(20);
    d4[3] = read_u8(22);
    d4[4] = read_u8(24);
    d4[5] = read_u8(26);
    d4[6] = read_u8(28);
    d4[7] = read_u8(30);

    // 4) write into bytes in GUID memory order (little-endian for first three fields)
    std::array<uint8_t, 16> out{};
    out[0] = (uint8_t)(data1 & 0xFF);
    out[1] = (uint8_t)((data1 >> 8) & 0xFF);
    out[2] = (uint8_t)((data1 >> 16) & 0xFF);
    out[3] = (uint8_t)((data1 >> 24) & 0xFF);

    out[4] = (uint8_t)(data2 & 0xFF);
    out[5] = (uint8_t)((data2 >> 8) & 0xFF);

    out[6] = (uint8_t)(data3 & 0xFF);
    out[7] = (uint8_t)((data3 >> 8) & 0xFF);

    for (int i = 0; i < 8; i++) out[8 + i] = d4[i];

    return out;
}
// Optional: if you have a C2S_Quit kind in RWire, uncomment the SendRawFrame.
// Otherwise, a transport-level disconnect is enough (server already saves on disconnect).
static void GracefulLogout(NetState& st)
{
    g_shutting_down.store(true, std::memory_order_release);

    // If you’ve defined RWire::Kind::C2S_Quit on the server, this is a nice courtesy ping:
    // SendRawFrame(RWire::Kind::C2S_Quit, nullptr, 0);

    // Stop tx thread so nothing else queues while we disconnect.
    g_tx.stop();
    g_rx.stop();
    // Proactively disconnect the socket so the server gets the event immediately.
    if (st.h) {
        rift_client_disconnect(st.h);

        // Pump a few polls to flush any pending frames/acks out of the IOCP queue.
        for (int i = 0; i < 10; ++i) {
            (void)rift_client_poll(st.h, 5);
#if _WIN32
            Sleep(5);
#else
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
#endif
        }

        rift_client_destroy(st.h);
        st.h = nullptr;
    }

    st.connected.store(false, std::memory_order_release);
}


// ---------- main ----------
int main(int argc, char** argv)
{
    // --- Parse CLI ---
    const char* host = "155.138.129.238";
    //const char* host = "127.0.0.1";
    uint16_t    port = 10101;
    std::string rpakPath = "rift.assets.rpak";
    std::string sessionGuidStr;  // NEW

    for (int i = 1; i < argc; ++i) {
        if (std::strncmp(argv[i], "--host=", 7) == 0) host = argv[i] + 7;
        else if (std::strncmp(argv[i], "--port=", 7) == 0) port = (uint16_t)std::atoi(argv[i] + 7);
        else if (std::strncmp(argv[i], "--rpak=", 7) == 0) rpakPath = argv[i] + 7;
        else if (std::strncmp(argv[i], "--session=", 10) == 0) sessionGuidStr = argv[i] + 10;   // NEW
    }

    // Optional env fallback:
    if (sessionGuidStr.empty()) {
        if (const char* s = std::getenv("RIFT_SESSION_GUID")) sessionGuidStr = s;
    }


    // --- Networking boot ---
    RiftNet::Logging::Logger::Init();
    TimerResolutionScope _hires(1);
    NetState net;
    if (!sessionGuidStr.empty()) {
        net.sessionSid = parseGuidStringToBytes(sessionGuidStr);
        net.hasSessionSid = true;
    }
    else {
        spdlog::warn("No --session=GUID provided; server will reject Join until you send a token.");
    }

    RiftClientConfig cfg{}; cfg.event_callback = &OnClientEvent; cfg.user_data = &net;
    net.h = rift_client_create(&cfg);
    if (!net.h) { spdlog::critical("rift_client_create failed"); return 10; }
    if (rift_client_connect(net.h, host, port) != RIFT_SUCCESS) { spdlog::critical("connect failed to {}:{}", host, (unsigned)port); return 11; }
    for (int i = 0; i < 200 && !net.connected.load(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    if (!net.connected.load()) spdlog::warn("Not connected yet; continuing…");
    g_tx.start(net.h);
    SendClientHello(net);                               // 1) Hello

    if (net.hasSessionSid) {                           // 2) Token (16B)
        SendSessionToken(net.sessionSid);
    }
    else {
        spdlog::warn("Session token missing; Join will be ignored by server.");
    }

    //SendJoinOnce(net, "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee", "brinn");  // 3) Join



    // --- Window + bgfx ---
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS) != 0) { spdlog::critical("SDL_Init failed: {}", SDL_GetError()); return 12; }
    int width = 1600, height = 900;
    SDL_Window* win = SDL_CreateWindow("RiftForgedClient3D",
        SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, width, height,
        SDL_WINDOW_SHOWN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI);
    if (!win) { spdlog::critical("SDL_CreateWindow failed: {}", SDL_GetError()); return 12; }
    int drawW = width, drawH = height; SDL_GetWindowSize(win, &drawW, &drawH);
    SDL_SysWMinfo wmi; SDL_VERSION(&wmi.version);
    if (!SDL_GetWindowWMInfo(win, &wmi)) { spdlog::critical("SDL_GetWindowWMInfo failed: {}", SDL_GetError()); return 12; }

    bgfx::PlatformData pd{}; pd.nwh = wmi.info.win.window;
    bgfx::Init init{}; init.type = bgfx::RendererType::Count; init.platformData = pd;
    init.resolution.width = (uint32_t)drawW; init.resolution.height = (uint32_t)drawH; init.resolution.reset = BGFX_RESET_VSYNC;

    auto tryInit = [&](bgfx::RendererType::Enum r)->bool { bgfx::Init i = init; i.type = r; return bgfx::init(i); };
#if _WIN32
    if (!(tryInit(bgfx::RendererType::Direct3D11) || tryInit(bgfx::RendererType::OpenGL)
        || tryInit(bgfx::RendererType::Direct3D12) || tryInit(bgfx::RendererType::Vulkan))) {
        spdlog::critical("bgfx init failed"); return 13;
    }
#else
    if (!(tryInit(bgfx::RendererType::Vulkan) || tryInit(bgfx::RendererType::OpenGL))) {
        spdlog::critical("bgfx init failed"); return 13;
    }
#endif

    bgfx::setViewClear(0, BGFX_CLEAR_COLOR | BGFX_CLEAR_DEPTH, 0x303030ff, 1.0f, 0);
    bgfx::setViewRect(0, 0, 0, (uint16_t)init.resolution.width, (uint16_t)init.resolution.height);
    bgfx::setDebug(BGFX_DEBUG_TEXT);

    // Pipelines
    // Debug + skinned
    {
        const float s = 0.5f;
        PosOnly cubeVerts[8] = {
            {-s,-s,-s},{+s,-s,-s},{+s,+s,-s},{-s,+s,-s},
            {-s,-s,+s},{+s,-s,+s},{+s,+s,+s},{-s,+s,+s},
        };
        static const uint16_t CUBE_IND[] = {
            0,1,2, 0,2,3,  4,6,5, 4,7,6,
            0,4,5, 0,5,1,  1,5,6, 1,6,2,
            2,6,7, 2,7,3,  3,7,4, 3,4,0
        };
        PosOnly::layout(g_vlayout);
        g_vbCube = bgfx::createVertexBuffer(bgfx::copy(cubeVerts, sizeof(cubeVerts)), g_vlayout);
        g_ibCube = bgfx::createIndexBuffer(bgfx::copy(CUBE_IND, sizeof(CUBE_IND)));
        g_prog = makeProgram("vs_color.bin", "fs_color.bin");
        u_tint = bgfx::createUniform("u_tint", bgfx::UniformType::Vec4);
        u_terrainParams = bgfx::createUniform("u_terrainParams", bgfx::UniformType::Vec4);

        g_skinProg = makeProgram("vs_skinned_basic.bin", "fs_skinned_basic.bin");
        // DO NOT create u_modelViewProj; use setTransform + setViewTransform.
        u_jointA = bgfx::createUniform("u_jointA", bgfx::UniformType::Mat4, 48);
        u_jointB = bgfx::createUniform("u_jointB", bgfx::UniformType::Mat4, 16);
    }

    TerrainV::layout(g_terrainLayout);
    g_terrainProg = makeTerrainProgram();
    u_mvpTerrain = bgfx::createUniform("u_modelViewProj", bgfx::UniformType::Mat4); // explicit for raw HLSL terrain
    s_diffuse = bgfx::createUniform("s_diffuse", bgfx::UniformType::Sampler);
    s_normal = bgfx::createUniform("s_normal", bgfx::UniformType::Sampler);

    // --- OPEN RPAK & load assets ---
    try {
        gPack = std::make_unique<Rpak>(rpakPath.c_str());
        std::error_code ec; auto abs = std::filesystem::absolute(rpakPath, ec);
        uintmax_t fsz = std::filesystem::file_size(abs, ec);
        spdlog::info("RPAK opened: {}  ({} bytes)", abs.string(), (unsigned long long)fsz);
    }
    catch (const std::exception& e) {
        spdlog::critical("Failed to open RPAK '{}': {}", rpakPath.c_str(), e.what()); return 14;
    }
    {
        // Root where you placed skeleton.ozz and clips/*.ozz
        // If yours are inside the exe folder: e.g., "."
        const std::string root = ".";

        // (name, relative-or-absolute path). Keep names short (used later by server id mapping)
        std::vector<std::pair<std::string, std::string>> clips = {
            {"A_TPose", "Animations/AnimationLibrary_Godot_Standard/clips/A_TPose.ozz"},
            {"Idle",    "Animations/AnimationLibrary_Godot_Standard/clips/Idle.ozz"},
            {"Melee",   "Animations/AnimationLibrary_Godot_Standard/clips/Melee_Slash.ozz"},
            {"Bow",     "Animations/AnimationLibrary_Godot_Standard/clips/Bow_Shoot.ozz"},
            {"Run",     "Animations/AnimationLibrary_Godot_Standard/clips/Run.ozz"},
        };

        if (!gRigPkg.load(root, clips)) {
            spdlog::error("[ozz] rig package load failed (skeleton+clips)");
        }
        const ozz::animation::Animation* idle =
            gRigPkg.bank.get("Idle") ? gRigPkg.bank.get("Idle") : gRigPkg.bank.get("A_TPose");
        if (idle && !gAnimPlayer.bind(&gRigPkg.rig, idle)) {
            spdlog::warn("[ozz] bind failed (clip duration 0 or bad skeleton)");
            spdlog::info("[ozz] joints={}  Idle? {}  Tpose? {}",
                gRigPkg.rig.numJoints(),
                gRigPkg.bank.get("Idle") ? "yes" : "no",
                gRigPkg.bank.get("A_TPose") ? "yes" : "no");

        }
        if (gRigPkg.rig.numJoints() > 0) gAnimPlayer.tick(0.f);

        else {
            // --- BUILD INVERSE BIND HERE (float[16]) ---
            {
                const int J = gRigPkg.rig.numJoints();
                g_invBindF16.assign(J, {}); // J entries of float[16]

                // Rest pose locals = identity (bind pose).
                std::vector<ozz::math::SoaTransform> restLoc(J);
                for (auto& l : restLoc) {
                    l.translation = ozz::math::SoaFloat3::zero();
                    l.rotation = ozz::math::SoaQuaternion::identity();
                    l.scale = ozz::math::SoaFloat3::one();
                }

                // Bind (rest) globals from ozz.
                std::vector<ozz::math::Float4x4> bindGlobals(J);
                ozz::animation::LocalToModelJob l2m{};
                l2m.skeleton = &gRigPkg.rig.skeleton;
                l2m.input = ozz::make_span(restLoc);
                l2m.output = ozz::make_span(bindGlobals);
                l2m.root = nullptr;
                l2m.Run();

                // Invert each to float[16].
                for (int j = 0; j < J; ++j) {
                    float M[16];
                    OzzToF16(bindGlobals[j], M);
                    //InvertF16(g_invBindF16[j].data(), M); // bx::mtxInverse writes to out
                }

                spdlog::info("[ozz] built invBindF16: {}", (int)g_invBindF16.size());
            }


            spdlog::info("[ozz] built invBindF16={} joints; first invBind[0][0]={:.3f}",
                (int)g_invBindF16.size(),
                g_invBindF16.empty() ? 0.f : g_invBindF16[0][0]);

            // ...then bind a clip and tick as you already do:
            const ozz::animation::Animation* idle =
                gRigPkg.bank.get("Idle") ? gRigPkg.bank.get("Idle") : gRigPkg.bank.get("A_TPose");
            if (idle && !gAnimPlayer.bind(&gRigPkg.rig, idle)) {
                spdlog::warn("[ozz] bind failed (clip duration 0 or bad skeleton)");
            }
            if (gRigPkg.rig.numJoints() > 0) gAnimPlayer.tick(0.f);
            // ...
        }

    }

    // Superhuman model (prefer skinned, fallback to rigid)
    {
        static constexpr uint64_t RF_HASH_MESH_SUPERHUMAN_MAN = 0x6e415e0b2a6b19b5ULL;
        auto manBlob = gPack->read(RF_HASH_MESH_SUPERHUMAN_MAN);
        spdlog::info("probe 'rf:mesh/Superhuman_Man.v1'  size={}", manBlob.size());
        bool okSkin = false;

        if (!manBlob.empty()) {
            SkinnedV::layout(g_skinLayout);
            okSkin = BuildSuperhumanFromGLB(manBlob);
            if (okSkin) spdlog::info("Superhuman_Man (skinned) built: {} prims.", g_superSkinned.size());
            else if (BuildSuperhumanFromGLB(manBlob)) spdlog::info("Superhuman_Man (rigid) built: {} prims.", g_superhuman.size());
            else spdlog::error("Failed to build Superhuman_Man (any).");
        }
        else {
            spdlog::warn("Superhuman_Man not found in pack; cubes will be used.");
        }
    }
    spdlog::info("skinned prims: {}", g_superSkinned.size());
    spdlog::info("rigid prims:   {}", g_superhuman.size());
    spdlog::info("joints: {}", gRigPkg.rig.numJoints());

    // Load terrain textures from RPAK by hash
    {
        const uint64_t HASH_TERRAIN_DIFFUSE = 0x1f789c94681ff698ULL;
        const uint64_t HASH_TERRAIN_NORMAL = 0x3dea4540a0a78f3bULL;
        auto diffBytes = gPack->read(HASH_TERRAIN_DIFFUSE);
        auto normBytes = gPack->read(HASH_TERRAIN_NORMAL);
        if (diffBytes.empty()) spdlog::error("[terrain] diffuse bytes empty (hash=0x{:016x})", (unsigned long long)HASH_TERRAIN_DIFFUSE);
        else                   g_texDiffuse = loadTextureFromBytes(diffBytes, "TerrainDiffuse");
        if (normBytes.empty()) spdlog::error("[terrain] normal bytes empty (hash=0x{:016x})", (unsigned long long)HASH_TERRAIN_NORMAL);
        else                   g_texNormal = loadTextureFromBytes(normBytes, "TerrainNormal");
    }

    // --- Terrain meshes ---
    bool flipWinding = false;
    TerrainCfg tcfg = readTerrainCfgFromEnv(argc, argv);
    auto terrainMeshes = loadAllTerrainMeshes(tcfg, flipWinding);

    bool running = true, rotating = false;
    float yaw = 0.0f, pitch = -0.9f, dist = 18.0f;
    bool showGrid = true, showTerrain = true; CullMode cullMode = CullMode::Off; bool prevSpace = false;

    auto last = std::chrono::high_resolution_clock::now();
    auto lastPing = std::chrono::steady_clock::now();
    SDL_SetRelativeMouseMode(SDL_TRUE);

    // Initialize idle timers
    net.last_input = std::chrono::steady_clock::now();
    net.last_packet = std::chrono::steady_clock::now();
    net.last_my_seen = std::chrono::steady_clock::now();

    while (running) {
        bool mouseMoved = false;

        SDL_Event e{}; bool firedHeavy = false, firedBasic = false;
        bool anyInputThisFrame = false;
        while (SDL_PollEvent(&e)) {
            switch (e.type) {
            case SDL_QUIT:
                GracefulLogout(net);
                running = false;
            break;            case SDL_WINDOWEVENT:
                if (e.window.event == SDL_WINDOWEVENT_SIZE_CHANGED || e.window.event == SDL_WINDOWEVENT_RESIZED) {
                    SDL_GetWindowSize(win, &drawW, &drawH);
                    if (drawW > 0 && drawH > 0) { bgfx::reset((uint32_t)drawW, (uint32_t)drawH, init.resolution.reset); bgfx::setViewRect(0, 0, 0, (uint16_t)drawW, (uint16_t)drawH); }
                } break;
            case SDL_MOUSEWHEEL: dist -= (float)e.wheel.y * 0.9f; dist = bx::clamp(dist, 2.0f, 300.0f); anyInputThisFrame = true; break;
            case SDL_MOUSEBUTTONDOWN:
                if (e.button.button == SDL_BUTTON_LEFT) { firedBasic = true;  anyInputThisFrame = true; }
                if (e.button.button == SDL_BUTTON_RIGHT) { firedHeavy = true;  anyInputThisFrame = true; }
                break;

            case SDL_MOUSEBUTTONUP:
                if (e.button.button == SDL_BUTTON_MIDDLE) { rotating = false; SDL_SetRelativeMouseMode(SDL_FALSE); }
                anyInputThisFrame = true;
                break;
            case SDL_MOUSEMOTION: {
                yaw += (float)e.motion.xrel * 0.005f;
                pitch += (float)e.motion.yrel * 0.005f;
                pitch = bx::clamp(pitch, -1.45f, 1.45f);
                mouseMoved = true;
                anyInputThisFrame = true;
            } break;
            case SDL_KEYDOWN:
                anyInputThisFrame = true;
                switch (e.key.keysym.sym) {
                case SDLK_g: showGrid = !showGrid; break;
                case SDLK_t: showTerrain = !showTerrain; break;
                case SDLK_f: {
                    g_flipRows = !g_flipRows;
                    for (auto& m : terrainMeshes) { if (bgfx::isValid(m.vbh)) bgfx::destroy(m.vbh); if (bgfx::isValid(m.ibh)) bgfx::destroy(m.ibh); }
                    terrainMeshes = loadAllTerrainMeshes(tcfg, flipWinding);
                } break;
                case SDLK_v: {
                    flipWinding = !flipWinding;
                    for (auto& m : terrainMeshes) { if (bgfx::isValid(m.vbh)) bgfx::destroy(m.vbh); if (bgfx::isValid(m.ibh)) bgfx::destroy(m.ibh); }
                    terrainMeshes = loadAllTerrainMeshes(tcfg, flipWinding);
                } break;
                case SDLK_i:
                {
                    const bool isShift = (e.key.keysym.mod & KMOD_SHIFT) != 0;

                    // Shift+I toggles sticky mode (optional)
                    if (isShift) {
                        g_invSticky = !g_invSticky;
                        // If turning sticky on and panel is up, keep it up; if turning sticky off and panel is up,
                        // give it a fresh 5s timeout so it fades naturally.
                        if (g_showInv && !g_invSticky) g_invShowUntil = nowSeconds() + 5.0;
                        break;
                    }

                    // Plain I: toggle panel
                    if (g_showInv) {
                        // hide
                        g_showInv = false;
                    }
                    else {
                        // show immediately & ask server for fresh summary
                        g_showInv = true;
                        g_invShowUntil = nowSeconds() + 5.0;   // if sticky is off, we auto-hide
                        SendRequestInventory();
                    }
                    break;
                }

                case SDLK_TAB:
                    if ((e.key.keysym.mod & KMOD_SHIFT) != 0) {
                        // next loadout 0..2 then server will echo ActiveSetChanged
                        uint8_t nextL = static_cast<uint8_t>((net.activeLoadout + 1) % 3);
                        SendSetActiveLoadout(nextL);
                    }
                    else {
                        SendSwapActiveSet();
                    }
                    break;

                case SDLK_u: cullMode = (CullMode)(((int)cullMode + 1) % 3); break;
                case SDLK_ESCAPE:
                    GracefulLogout(net);
                    running = false;
                    break;
                case SDLK_RETURN:
                {
                    // Reconnect on demand if we're not connected, or if the channel looks stalled,
                    // or if the UI says respawn/reconnect, but only if we're not shutting down.
                    if (!g_shutting_down.load(std::memory_order_acquire))
                    {
                        const auto nowSteady = std::chrono::steady_clock::now();
                        const double sincePktS = std::chrono::duration<double>(nowSteady - net.last_packet).count();
                        const double sinceSnapS = std::chrono::duration<double>(nowSteady - net.last_snapshot).count();
                        const double sincePongS = std::chrono::duration<double>(nowSteady - net.last_pong).count();

                        const bool stallByNoPackets = sincePktS > kNoPacketsGraceS;
                        const bool stallByNoSnapshot = sinceSnapS > kNoSnapshotGraceS;
                        const bool stallByLowSnaps = net.lowSnapAccumS > kSustainedLowSnapS;
                        const bool stallByPong = sincePongS > kPongTimeoutS;

                        const bool stalledNow = stallByNoPackets || stallByNoSnapshot || stallByLowSnaps || stallByPong;

                        if (!net.connected.load() || stalledNow || net.awaiting_respawn.load() || net.idle_overlay.load())
                        {
                            net.idle_overlay.store(true);
                            Reconnect(net, host, port);
                        }
                    }
                } break;

                case SDLK_1: SendAbilityIntent(net, kAbilitySlotIds[0]); break;
                case SDLK_2: SendAbilityIntent(net, kAbilitySlotIds[1]); break;
                case SDLK_3: SendAbilityIntent(net, kAbilitySlotIds[2]); break;
                case SDLK_4: SendAbilityIntent(net, kAbilitySlotIds[3]); break;
                case SDLK_5: SendAbilityIntent(net, kAbilitySlotIds[4]); break;
                default: break;
                } break;
            default: break;
            }
        }

        if (anyInputThisFrame) net.last_input = std::chrono::steady_clock::now();

        //SendJoinOnce(net, "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee", "brinn");

        // Pump network I/O so OnClientEvent queues packets into net.inbox
        (void)rift_client_poll(net.h, 0);

        // Now drain + decode snapshots/events
        NetDrainAndDecode(net);

        auto now = std::chrono::steady_clock::now();
        if (now - lastPing > std::chrono::seconds(2)) { SendPing(); lastPing = now; }


        // Track “my entity” presence for respawn overlay
        {
            const uint32_t myId = net.my_id.load();
            if (myId != 0 && net.ents.find(myId) != net.ents.end()) {
                net.last_my_seen = now;
                if (net.awaiting_respawn.load()) net.awaiting_respawn.store(false);
            }
            else {
                // Only consider showing respawn if snapshots still flowing (i.e., we're connected)
                if (net.connected.load() && net.snaps_last_sec > 0) {
                    double msMissing = std::chrono::duration<double, std::milli>(now - net.last_my_seen).count();
                    if (msMissing > kDeadDetectMs) {
                        net.awaiting_respawn.store(true);
                    }
                }
            }
        }

        auto tnow = std::chrono::high_resolution_clock::now(); float dt = std::chrono::duration<float>(tnow - last).count(); last = tnow;

        // NEW: decide projectile/actor for every entity BEFORE any rendering
        UpdateTracksForFrame(net, dt);
        gAnimPlayer.tick(dt);
        gc_tracks();
        double tnowSec = nowSeconds();


        // BIG PAUSE detector (OS backgrounded / throttled)
        if (!g_shutting_down.load(std::memory_order_acquire) &&
            dt > (float)kBigPauseReconnectS && net.connected.load()) {
            net.idle_overlay.store(true);
            Reconnect(net, host, port);
        }

        // ---- Network watchdogs ----
        {
            const auto nowSteady = now;
            const double sinceInputS = std::chrono::duration<double>(nowSteady - net.last_input).count();
            const double sincePktS = std::chrono::duration<double>(nowSteady - net.last_packet).count();
            const double sinceSnapS = std::chrono::duration<double>(nowSteady - net.last_snapshot).count();
            const double sincePongS = std::chrono::duration<double>(nowSteady - net.last_pong).count();

            // Accumulate sustained-low-snapshot time
            if (net.snaps_last_sec < kMinSnapsHealthy) net.lowSnapAccumS += dt;
            else                                        net.lowSnapAccumS = 0.0;

            const bool stallByNoPackets = sincePktS > kNoPacketsGraceS;
            const bool stallByNoSnapshot = sinceSnapS > kNoSnapshotGraceS;
            const bool stallByLowSnaps = net.lowSnapAccumS > kSustainedLowSnapS;
            const bool stallByPong = sincePongS > kPongTimeoutS;

            const bool stalled = stallByNoPackets || stallByNoSnapshot || stallByLowSnaps || stallByPong;

            if (!g_shutting_down.load(std::memory_order_acquire) &&
                net.connected.load() &&
                (stallByNoPackets || stallByNoSnapshot || stallByLowSnaps || stallByPong)) {
                net.idle_overlay.store(true);
                Reconnect(net, host, port);
            }
            // Optional “server-friendly” kick after very long no-input
           /* if (sinceInputS > kIdleInputDisconnectS && net.connected.load()) {
                net.idle_overlay.store(true);
                Reconnect(net, host, port);
            }*/
        }
        float aimX = 0.0f, aimY = 1.0f; ComputeAimXYFromAngles(yaw, pitch, aimX, aimY);
        const Uint8* ks = SDL_GetKeyboardState(nullptr);
        const bool holdW = ks[SDL_SCANCODE_W] != 0, holdA = ks[SDL_SCANCODE_A] != 0, holdS = ks[SDL_SCANCODE_S] != 0, holdD = ks[SDL_SCANCODE_D] != 0;
        const bool spaceHeld = ks[SDL_SCANCODE_SPACE] != 0;
        // inputs
        const bool holdQ = ks[SDL_SCANCODE_Q] != 0;
        const bool holdE = ks[SDL_SCANCODE_E] != 0;

        // desired turn speed (tune to taste)
        const float kTurnRateDegPerSec = -210.0f; // smooth but snappy

        // per-frame delta
        float turnAxis = (holdE ? 1.0f : 0.0f) - (holdQ ? 1.0f : 0.0f); // E=+1, Q=-1
        float yawDeltaDeg = turnAxis * kTurnRateDegPerSec * dt;



        auto clamp1 = [](float v) { return v < -1.f ? -1.f : (v > 1.f ? 1.f : v); };
        float strafe = 0, forward = 0, yawDir = 0;
        if (holdW) forward += 1; if (holdS) forward -= 1; if (holdD) strafe -= 1; if (holdA) strafe += 1;
        if (holdQ) yawDir += 0.45;  if (holdE) yawDir -= 0.45;

        strafe = clamp1(strafe); forward = clamp1(forward); yawDir = clamp1(yawDir);

        const bool netDegraded =
            net.idle_overlay.load() ||
            (std::chrono::duration<double>(std::chrono::steady_clock::now() - net.last_snapshot).count() > 0.75);
        // send independent of movement

        const bool shiftL = ks[SDL_SCANCODE_LSHIFT] != 0;
        const bool shiftR = ks[SDL_SCANCODE_RSHIFT] != 0;
        const bool sprintHeld = shiftL || shiftR;
        if (!netDegraded) {
            SendTurnDelta(net, yawDeltaDeg);
            // file-scope
            static float g_prevStrafe = 0.f, g_prevForward = 0.f;

            // each frame:
            const bool changed = (strafe != g_prevStrafe) || (forward != g_prevForward);

            if (net.moveLimiter.consume()) {
                // Always send on change, and also send at least a heartbeat every ~150ms
                static double lastSend = 0.0;
                const double now = nowSeconds();
                const bool heartbeat = (now - lastSend) > 0.15;

                if (changed || heartbeat) {
                    SendMovementRawWithFlags(net, strafe, forward, aimX, aimY, sprintHeld);
                    lastSend = now;
                }
            }

            g_prevStrafe = strafe;
            g_prevForward = forward;

            if (firedBasic)  SendBasicAttack(net);
            if (firedHeavy)  SendAbilityIntent(net, kHeavyAttackAbilityId);
            if (spaceHeld && !prevSpace) {
                SendAimUpdate(net, aimX, aimY);
                SendRiftStep(net, holdW, holdA, holdS, holdD);
            }
        }
        prevSpace = spaceHeld;

        // camera anchor at head/shoulder height (capsule center + 0.20 m)
        bx::Vec3 anchor{ 0,0,0 };
        if (uint32_t my = net.my_id.load()) {
            auto it = net.ents.find(my);
            if (it != net.ents.end()) {
                const MiniT& me = it->second;

                float eyeY = me.pz + kEyeFromCenter;      // 1.8 m above ground when center is 1.6
                // Safety: never dip the anchor below terrain (e.g., spawn skin jitter)
                float terrY;
                if (sampleHeightAt(tcfg, me.px, me.py, terrY))
                    eyeY = std::max(eyeY, terrY + 0.05f);

                anchor = bx::Vec3(me.px, eyeY, me.py);
            }
        }


        const float cy = std::cosf(pitch), sy = std::sinf(pitch), cx = std::cosf(yaw), sx = std::sinf(yaw);
        bx::Vec3 camOff{ dist * cy * sx, dist * sy, dist * cy * cx };
        bx::Vec3 eye = bx::add(anchor, camOff);
        ClampEyeAboveTerrain(tcfg, anchor, eye);

        float view[16]; bx::mtxLookAt(view, eye, anchor, bx::Vec3{ 0,1,0 });
        float proj[16]; bx::mtxProj(proj, 60.0f, float(drawW) / float(drawH), 0.1f, 6000.0f, bgfx::getCaps()->homogeneousDepth);
        // Find current tile anchor (Shard "point") from my position (or 0,0 if unknown)
        float tileAx = 0.0f, tileAz = 0.0f;
        {
            // Use my entity if present; else leave at 0,0 (terrain still renders fine)
            const uint32_t my = net.my_id.load();
            if (auto it = net.ents.find(my); it != net.ents.end()) {
                ComputeTileAnchor(tcfg, it->second.px, it->second.py, tileAx, tileAz);
            }
        }

        // Build view with an extra translate of -tileAnchor in XZ (Y is up)
        float viewRaw[16];  bx::mtxLookAt(viewRaw, eye, anchor, bx::Vec3{ 0,1,0 });
        float Ttile[16];    bx::mtxTranslate(Ttile, -tileAx, 0.0f, -tileAz);


        bgfx::setViewTransform(0, view, proj);

        //bgfx::setViewTransform(0, view, proj);
        bgfx::touch(0);

        float viewProj[16]; bx::mtxMul(viewProj, proj, view);

        // draw terrain
        if (showTerrain) drawTerrain(terrainMeshes, cullMode, viewProj);

        // grid near me
        const uint32_t myId = net.my_id.load();
        if (showGrid) {
            if (auto it = net.ents.find(myId); it != net.ents.end()) { const MiniT& me = it->second; drawGridAt(me.px, me.py, 120, 5.0f); }
            else { drawGridAt(0, 0, 120, 5.0f); }
        }
        // advance time
        if (g_activeAnim >= 0 && g_activeAnim < (int)g_anims.size()) {
            const Animation& A = g_anims[g_activeAnim];
            g_animTime += dt;
            if (A.duration > 0.f) {
                while (g_animTime > A.duration) g_animTime -= A.duration; // loop
            }
            // start from bind TRS
            std::vector<NodeTRS> cur = g_nodes;

            auto lerp = [](float a, float b, float t) { return a + (b - a) * t; };
            auto slerpQ = [](const float a[4], const float b[4], float t, float out[4]) {
                // minimal slerp (assume normalized)
                float cosv = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
                float sign = (cosv < 0.f) ? -1.f : 1.f; float bb[4] = { b[0] * sign,b[1] * sign,b[2] * sign,b[3] * sign };
                cosv = fabsf(cosv);
                float k0, k1;
                if (1.f - cosv < 1e-5f) { k0 = 1.f - t; k1 = t; }
                else {
                    float ang = acosf(cosv); float s = 1.f / sinf(ang);
                    k0 = sinf((1.f - t) * ang) * s; k1 = sinf(t * ang) * s;
                }
                out[0] = a[0] * k0 + bb[0] * k1; out[1] = a[1] * k0 + bb[1] * k1; out[2] = a[2] * k0 + bb[2] * k1; out[3] = a[3] * k0 + bb[3] * k1;
                };

            auto sample1 = [&](const AnimSampler& S, float t, int comps, float* out) {
                // linear search is fine for now; replace with binary if needed
                size_t k1 = 0;
                while (k1 + 1 < S.input.size() && S.input[k1 + 1] < t) ++k1;
                size_t k2 = std::min(k1 + 1, S.input.size() - 1);
                float t0 = S.input[k1], t1 = S.input[k2];
                float alpha = (t1 > t0) ? (t - t0) / (t1 - t0) : 0.f;
                if (comps == 4) { slerpQ(&S.output[k1 * 4], &S.output[k2 * 4], alpha, out); }
                else {
                    for (int c = 0; c < comps; c++) {
                        out[c] = lerp(S.output[k1 * comps + c], S.output[k2 * comps + c], alpha);
                    }
                }
                };

            // apply channels
            for (const auto& ch : A.channels) {
                const AnimSampler& S = A.samplers[ch.sampler];
                float v[4] = { 0,0,0,1 };
                if (ch.path == AnimChannel::R) sample1(S, g_animTime, 4, v);
                else                           sample1(S, g_animTime, 3, v);
                NodeTRS& n = cur[ch.targetNode];
                if (ch.path == AnimChannel::T) { n.t[0] = v[0]; n.t[1] = v[1]; n.t[2] = v[2]; n.hasMtx = false; }
                if (ch.path == AnimChannel::S) { n.s[0] = v[0]; n.s[1] = v[1]; n.s[2] = v[2]; n.hasMtx = false; }
                if (ch.path == AnimChannel::R) { n.q[0] = v[0]; n.q[1] = v[1]; n.q[2] = v[2]; n.q[3] = v[3]; n.hasMtx = false; }
            }

            // rebuild palette for current pose
            BuildBindPosePalette(g_palette, cur, g_skinJoints, g_invBind);
            if (g_palette.empty() && !g_skinJoints.empty() && !g_invBind.empty()) {
                BuildBindPosePalette(g_palette, g_nodes, g_skinJoints, g_invBind);
            }
    
        }


        // draw entities (SNAPPED to terrain) with projectile branching
        for (const auto& kv : net.ents) {
            const uint32_t id = kv.first;
            const MiniT& t = kv.second;
            const uint32_t myId = net.my_id.load();

            const float centerY = t.pz;               // server-authoritative COM Z
            const float feetY = centerY - kCOMToFeet;  // where your model’s feet should stand

            // === NEW: ID-based immediate rendering ===
            if (isProjectileId(id)) {
                float S[16], RY[16], T[16], M0[16], M[16];
                bx::mtxScale(S, 0.1f, 0.1f, 0.1f);
                bx::mtxRotateY(RY, slugFacingYaw(id, t));
                bx::mtxMul(M0, RY, S);
                bx::mtxTranslate(T, t.px, centerY /* NOT terrain */, t.py);
                bx::mtxMul(M, M0, T);
                drawEntityBox(M, 0xff80ffd0u);
                continue;
            }


            // Non-projectile => always render as player model immediately
            float S[16], RY[16], T[16], M0[16], M[16];
            bx::mtxScale(S, 0.5f, 1.0f, 0.5f);
            bx::mtxRotateY(RY, t.yaw);
            bx::mtxMul(M0, S, RY);
            bx::mtxTranslate(T, t.px, feetY, t.py);
            bx::mtxMul(M, M0, T);

            const uint32_t col = (id == myId) ? RGBA(255, 220, 80) : RGBA(216, 216, 216);
            static bool loggedOnce = false;
            if (!loggedOnce) {
                spdlog::info("Uploading palette for {} joints (ozz={}  invBind={})",
                    std::min((int)gRigPkg.rig.numJoints(), (int)kMaxJoints),
                    gAnimPlayer.paletteSize(),
                    (int)g_invBindF16.size());
                loggedOnce = true;
            }

            if (!g_superSkinned.empty() && bgfx::isValid(g_skinProg))

                drawSuperhumanSkinned(M, view, proj, col);
            else
                drawSuperhuman(M, col);


            // Only draw the Superhuman model for entities classified as Actor.
            // (Let my own entity render regardless.)
            if (id != myId) {
                auto itTrack = g_track.find(id);
                if (itTrack == g_track.end() || itTrack->second.kind != RKind::Actor) {
                    // Unknown or not tracked yet: skip rendering the Superhuman.
                    continue;
                }
            }

            const uint32_t colMe = RGBA(255, 220, 80);  // yellow
            const uint32_t colOther = RGBA(216, 216, 216);  // soft white/grey

     /*       if (!g_superSkinned.empty() && bgfx::isValid(g_skinProg))
                drawSuperhumanSkinned(M, view, proj, (id == myId) ? colMe : colOther);
            else
                drawSuperhuman(M, (id == myId) ? colMe : colOther);*/

        }
        SetUIOrtho((uint16_t)drawW, (uint16_t)drawH);

        // HUD text + overlays
        bgfx::dbgTextClear();

        // ---- UI (view 1) ----
        SetUIOrtho((uint16_t)drawW, (uint16_t)drawH);
        DrawHUD_MyBars(net, (uint16_t)drawW, (uint16_t)drawH);
        DrawNameplates(net, view, proj, (uint16_t)drawW, (uint16_t)drawH, tcfg, /*snapToTerrain*/true);
        DrawProgressBarsTopCenter((uint16_t)drawW, (uint16_t)drawH);
        DrawInventoryOverlay((uint16_t)drawW, (uint16_t)drawH, net.activeLoadout, net.activeSetB);

        // --- Crosshair ---
        {
            // reuse 2D view (view 1) set by SetUIOrtho above
            const float cx = drawW * 0.5f, cy = drawH * 0.5f;
            const float len = 6.0f, thick = 2.0f;
            // horizontal bar
            DrawRect2D(cx - len, cy - thick * 0.5f, len * 2.0f, thick, RGBA(255, 255, 255, 220));
            // vertical bar
            DrawRect2D(cx - thick * 0.5f, cy - len, thick, len * 2.0f, RGBA(255, 255, 255, 220));
        }


        const bgfx::Caps* caps = bgfx::getCaps();
        bgfx::dbgTextPrintf(0, 0, 0x0f, "RiftForgedClient3D  host=%s:%u", host, (unsigned)port);
        bgfx::dbgTextPrintf(0, 1, 0x0e, "Renderer: %s", caps ? bgfx::getRendererName(caps->rendererType) : "unknown");
        bgfx::dbgTextPrintf(0, 2, 0x0a, "dt=%.2fms  rtt=%.1fms  snaps/s=%u  ents=%u  myId=%u",
            dt * 1000.0f, net.rtt_ms.load(), net.snaps_last_sec, (unsigned)net.ents.size(), (unsigned)myId);
        bgfx::dbgTextPrintf(0, 5, 0x0A, "Inv: L%u Set%s   [I=req]  [Tab=swap]  [Shift+Tab=next]",
            net.activeLoadout, net.activeSetB ? "B" : "A");
        bgfx::dbgTextPrintf(0, 3, 0x0b, "yaw=%.2f pitch=%.2f dist=%.1f  anchor=(%.1f, %.1f, %.1f)",
            yaw, pitch, dist, anchor.x, anchor.y, anchor.z);
        // Auto-hide overlay once snapshots are healthy again (do this before drawing overlays)
        if (net.idle_overlay.load()) {
            const bool healthyNow =
                (net.snaps_last_sec >= kMinSnapsHealthy) &&
                (std::chrono::duration<double>(std::chrono::steady_clock::now() - net.last_snapshot).count() < 1.0);
            if (healthyNow) {
                net.idle_overlay.store(false);
                net.reconnect_attempts = 0;
            }
        }

        if (net.idle_overlay.load()) {
            DrawRect2D(0, 0, (float)drawW, (float)drawH, RGBA(0, 0, 0, 180));
            bgfx::dbgTextPrintf(2, 6, 0x0f, "Disconnected due to inactivity / background stall.");
            bgfx::dbgTextPrintf(2, 7, 0x0f, "Press ENTER to reconnect.");
        }
        else if (net.awaiting_respawn.load()) {
            DrawRect2D(0, 0, (float)drawW, (float)drawH, RGBA(0, 0, 0, 140));
            bgfx::dbgTextPrintf(2, 6, 0x0f, "You are down.");
            bgfx::dbgTextPrintf(2, 7, 0x0f, "Press ENTER to respawn (temporary: reconnect).");
        }

        const char* cullTxt = (cullMode == CullMode::Off) ? "off" : (cullMode == CullMode::CullCW ? "CW" : "CCW");
        bgfx::dbgTextPrintf(0, 4, 0x09, "[T]errain=%s  [G]rid=%s  stride=%d  tiles=%zu  [U]Cull=%s  [V]FlipWinding=%s  [F]FlipRows=%s",
            showTerrain ? "on" : "off", showGrid ? "on" : "off", tcfg.stride, g_tiles.size(), cullTxt,
            flipWinding ? "yes" : "no", g_flipRows ? "yes" : "no");

        bgfx::frame();
        SDL_Delay(1);
    }

    // --- Teardown ---
    for (auto& m : terrainMeshes) {
        if (bgfx::isValid(m.vbh)) bgfx::destroy(m.vbh);
        if (bgfx::isValid(m.ibh)) bgfx::destroy(m.ibh);
    }
    terrainMeshes.clear();

    for (auto& p : g_superSkinned) { if (bgfx::isValid(p.vbh)) bgfx::destroy(p.vbh); if (bgfx::isValid(p.ibh)) bgfx::destroy(p.ibh); }
    g_superSkinned.clear();

    for (auto& p : g_superhuman) { if (bgfx::isValid(p.vbh)) bgfx::destroy(p.vbh); if (bgfx::isValid(p.ibh)) bgfx::destroy(p.ibh); }
    g_superhuman.clear();

    if (bgfx::isValid(u_jointA))      bgfx::destroy(u_jointA);
    if (bgfx::isValid(u_jointB))      bgfx::destroy(u_jointB);
    if (bgfx::isValid(g_skinProg))    bgfx::destroy(g_skinProg);

    if (bgfx::isValid(u_mvpTerrain))  bgfx::destroy(u_mvpTerrain);
    if (bgfx::isValid(g_texDiffuse))  bgfx::destroy(g_texDiffuse);
    if (bgfx::isValid(g_texNormal))   bgfx::destroy(g_texNormal);
    if (bgfx::isValid(s_diffuse))     bgfx::destroy(s_diffuse);
    if (bgfx::isValid(s_normal))      bgfx::destroy(s_normal);
    if (bgfx::isValid(g_terrainProg)) bgfx::destroy(g_terrainProg);
    if (bgfx::isValid(u_terrainParams)) bgfx::destroy(u_terrainParams);

    if (bgfx::isValid(u_tint))   bgfx::destroy(u_tint);
    if (bgfx::isValid(g_ibCube)) bgfx::destroy(g_ibCube);
    if (bgfx::isValid(g_vbCube)) bgfx::destroy(g_vbCube);
    if (bgfx::isValid(g_prog))   bgfx::destroy(g_prog);

    bgfx::shutdown();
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
