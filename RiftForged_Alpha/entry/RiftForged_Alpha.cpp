// File: RiftForgedAlphaClient.cpp
// NetClient wrapper + DX11 (terrain/sky immediate pass + ui2d rect HUD) + wire RX diagnostics.
// Canonical: Y-up, Left-Handed, Column-Major. Forward is +Z when yaw=0.

#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS
#endif

#define NOMINMAX
#define SDL_MAIN_HANDLED
#define WIN32_LEAN_AND_MEAN

#include <windows.h>

#include <sdl2/SDL.h>
#include <sdl2/SDL_syswm.h>

#include <spdlog/spdlog.h>

#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "d3dcompiler.lib")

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
#include <type_traits>

using Microsoft::WRL::ComPtr;

#include "include/RMath.hpp"
#include "include/RiftRenderer/rr_dx11.hpp"
#include "include/RiftRenderer/rr_api.hpp"

// ---- RiftNet ----
#include "include/RiftNet/RiftClient.hpp"
#include "utilities/Logger/Logger.hpp"
#include "utilities/TimerResolution/TimerResolution.hpp"

#include "include/RiftShared/Abilities/AbilityTypes.hpp"
// ---- RiftHandler wire + messages ----
#include "include/c2s_messages/c2s_messages.hpp"
#include "include/s2c_messages/s2c_messages.hpp"
#include "include/net/rfh_wire_pack.hpp"
#include "include/net/client_shims.hpp"
#include "include/net/Wire_Dispatch_Client.hpp"

// ---- Transport (your headless wrapper) ----
#include "include/RiftForged_Alpha/ClientTransport.hpp"

namespace fs = std::filesystem;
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

    std::string s; s.reserve(32);
    for (char c : in) { if (c != '{' && c != '}' && c != '-' && c != ' ') s.push_back(c); }
    if (s.size() != 32) return {};

    auto r32 = [&](int o) { uint32_t v = 0; for (int i = 0; i < 8; i++) v = (v << 4) | (uint32_t)hex(s[o + i]); return v; };
    auto r16 = [&](int o) { uint16_t v = 0; for (int i = 0; i < 4; i++) v = (uint16_t)((v << 4) | (uint16_t)hex(s[o + i])); return v; };
    auto r8 = [&](int o) { return (uint8_t)(((hex(s[o]) & 0xF) << 4) | (hex(s[o + 1]) & 0xF)); };

    uint32_t d1 = r32(0); uint16_t d2 = r16(8), d3 = r16(12);
    uint8_t d4[8]; for (int i = 0; i < 8; i++) d4[i] = r8(16 + 2 * i);

    std::array<uint8_t, 16> out{};
    out[0] = uint8_t(d1 & 0xFF); out[1] = uint8_t((d1 >> 8) & 0xFF); out[2] = uint8_t((d1 >> 16) & 0xFF); out[3] = uint8_t((d1 >> 24) & 0xFF);
    out[4] = uint8_t(d2 & 0xFF); out[5] = uint8_t((d2 >> 8) & 0xFF);
    out[6] = uint8_t(d3 & 0xFF); out[7] = uint8_t((d3 >> 8) & 0xFF);
    for (int i = 0; i < 8; i++) out[8 + i] = d4[i];
    return out;
}

// =======================================================
// Minimal sim snapshot entity (Y-up)
// =======================================================
struct MiniT { float px{}, py{}, pz{}, yaw{}; uint8_t hp{}, will{}; };

// =======================================================
// Legacy header parse + tolerant snapshot decode
// =======================================================
static inline uint16_t rd16(const uint8_t* p) { return uint16_t(p[0]) | (uint16_t(p[1]) << 8); }
static inline uint32_t rd32(const uint8_t* p) { return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24); }
static inline uint16_t le16(const uint8_t* p) { return rd16(p); }
static inline uint32_t le32(const uint8_t* p) { return rd32(p); }

#pragma pack(push,1)
struct WireHeaderRFH_Legacy { uint32_t magic; uint16_t version; uint16_t kind; uint32_t payload; };
#pragma pack(pop)
static constexpr uint32_t RFH_MAGIC = 0x01484652u;

struct ParsedHeader { bool ok = false; uint16_t kind = 0, version = 0; uint32_t length = 0; size_t body_off = 0; };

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

// =======================================================
// RX debug counters + printing
// =======================================================
static std::mutex g_rxPrintMtx;
static std::atomic<int> g_rxVerboseBudget{ 40 };
static std::atomic<std::uint64_t> g_rxLastSummaryMs{ 0 };
static std::atomic<uint64_t> g_lastSnapPrintMs{ 0 };
static std::array<std::atomic<uint32_t>, 2048> g_rxKindCounts;
static std::atomic<uint32_t> g_rxOtherCounts{ 0 };

static inline const char* KindName(uint16_t k) {
    switch (k) {
    case (uint16_t)RWire::Kind::S2C_Snapshot:         return "S2C_Snapshot";
    case (uint16_t)RWire::Kind::S2C_JoinSuccess:      return "S2C_JoinSuccess";
    case (uint16_t)RWire::Kind::S2C_JoinFailed:       return "S2C_JoinFailed";
    case (uint16_t)RWire::Kind::S2C_Pong:             return "S2C_Pong";
    case (uint16_t)RWire::Kind::S2C_NameplateUpdate:  return "S2C_NameplateUpdate";
    case (uint16_t)RWire::Kind::S2C_ActionAccepted: return "S2C_ActionAccepted";
    case (uint16_t)RWire::Kind::S2C_ActionFailed: return "S2C_ActionFailed";
    case (uint16_t)RWire::Kind::S2C_RiftStep: return "S2C_RiftStep";
    case (uint16_t)RWire::Kind::S2C_ChatMessage: return "S2C_ChatMessage";
    case (uint16_t)RWire::Kind::S2C_ResourceUpdate: return "S2C_ActionFailed";
    default: return nullptr;
    }
}

static void RxPrintHeader_(const ParsedHeader& ph, size_t pktLen) {
    const char* nm = KindName(ph.kind);
    std::lock_guard<std::mutex> lk(g_rxPrintMtx);
    if (nm) std::printf("[rx] kind=%u(%s) ver=%u bodyLen=%u pktBytes=%zu bodyOff=%zu\n",
        (unsigned)ph.kind, nm, (unsigned)ph.version, (unsigned)ph.length, pktLen, ph.body_off);
    else   std::printf("[rx] kind=%u ver=%u bodyLen=%u pktBytes=%zu bodyOff=%zu\n",
        (unsigned)ph.kind, (unsigned)ph.version, (unsigned)ph.length, pktLen, ph.body_off);
}

static void RxSummaryTick_() {
    const std::uint64_t now = NowMs();
    const std::uint64_t last = g_rxLastSummaryMs.load(std::memory_order_acquire);
    if (last != 0 && (now - last) < 1000) return;

    std::uint64_t expected = last;
    if (!g_rxLastSummaryMs.compare_exchange_strong(expected, now, std::memory_order_acq_rel, std::memory_order_relaxed)) return;

    auto take = [&](uint16_t k)->uint32_t {
        if (k < g_rxKindCounts.size()) return g_rxKindCounts[k].exchange(0, std::memory_order_acq_rel);
        return 0;
        };

    const uint32_t cSnap = take((uint16_t)RWire::Kind::S2C_Snapshot);
    const uint32_t cJoin = take((uint16_t)RWire::Kind::S2C_JoinSuccess);
    const uint32_t cName = take((uint16_t)RWire::Kind::S2C_NameplateUpdate);
    const uint32_t cPong = take((uint16_t)RWire::Kind::S2C_Pong);
    const uint32_t cOther = g_rxOtherCounts.exchange(0, std::memory_order_acq_rel);

    std::lock_guard<std::mutex> lk(g_rxPrintMtx);
    std::printf("[rx/sec] snap=%u join_ok=%u nameplate=%u pong=%u other=%u\n", cSnap, cJoin, cName, cPong, cOther);
}

// ---- Tolerant snapshot -> MiniT map
template<class T>
static uint32_t ToU32Id(const T& v) {
    if constexpr (requires{ v.value; }) return (uint32_t)v.value;
    else if constexpr (requires{ v.v; }) return (uint32_t)v.v;
    else if constexpr (requires{ v.id; }) return (uint32_t)v.id;
    else if constexpr (requires{ v.raw; }) return (uint32_t)v.raw;
    else if constexpr (requires{ static_cast<uint32_t>(v); }) return (uint32_t)v;
    else return 0u;
}

template<class T>
static uint8_t ToU8_01Or255(const T& v, uint8_t fallback = 255) {
    double d = 0.0;
    if constexpr (requires{ v.value; }) d = (double)v.value;
    else if constexpr (requires{ static_cast<double>(v); }) d = (double)v;
    else return fallback;

    if (d <= 1.0) d *= 255.0;
    d = std::clamp(d, 0.0, 255.0);
    return (uint8_t)(d + 0.5);
}

template<class V>
static bool ReadXYZ(const V& p, float& x, float& y, float& z) {
    if constexpr (requires{ p.x; p.y; p.z; }) {
        using TX = std::remove_cv_t<decltype(p.x)>;
        using TY = std::remove_cv_t<decltype(p.y)>;
        using TZ = std::remove_cv_t<decltype(p.z)>;
        if constexpr (std::is_integral_v<TX> && std::is_integral_v<TY> && std::is_integral_v<TZ>) {
            x = (float)p.x * 0.001f; y = (float)p.y * 0.001f; z = (float)p.z * 0.001f;
        }
        else {
            x = (float)p.x; y = (float)p.y; z = (float)p.z;
        }
        return true;
    }
    else if constexpr (requires{ p[0]; p[1]; p[2]; }) {
        using TX = std::remove_cv_t<decltype(p[0])>;
        using TY = std::remove_cv_t<decltype(p[1])>;
        using TZ = std::remove_cv_t<decltype(p[2])>;
        if constexpr (std::is_integral_v<TX> && std::is_integral_v<TY> && std::is_integral_v<TZ>) {
            x = (float)p[0] * 0.001f; y = (float)p[1] * 0.001f; z = (float)p[2] * 0.001f;
        }
        else {
            x = (float)p[0]; y = (float)p[1]; z = (float)p[2];
        }
        return true;
    }
    return false;
}

static uint8_t ToU8_FromCurMax(uint32_t cur, uint32_t max, uint8_t fallback = 255) {
    if (max == 0) return fallback;
    double f = (double)cur / (double)max;
    f = std::clamp(f, 0.0, 1.0);
    return (uint8_t)(f * 255.0 + 0.5);
}

template<class Item>
static decltype(auto) UnwrapEntity(const Item& it) {
    if constexpr (requires{ it.state; }) return (it.state);
    else if constexpr (requires{ it.entity_state; }) return (it.entity_state);
    else return (it);
}

template<class Snapshot>
static bool SnapshotToMiniMap(const Snapshot& snap, std::unordered_map<uint32_t, MiniT>& out) {
    out.clear();

    auto pushOne = [&](const auto& item) {
        const auto& e = UnwrapEntity(item);

        uint32_t id = 0;
        if constexpr (requires{ e.entity_id; }) id = ToU32Id(e.entity_id);
        else if constexpr (requires{ e.id; }) id = ToU32Id(e.id);
        else if constexpr (requires{ e.entityId; }) id = ToU32Id(e.entityId);
        else return;

        float px = 0, py = 0, pz = 0; bool havePos = false;
        if constexpr (requires{ e.position; }) havePos = ReadXYZ(e.position, px, py, pz);
        else if constexpr (requires{ e.pos; })  havePos = ReadXYZ(e.pos, px, py, pz);
        else if constexpr (requires{ e.p; })    havePos = ReadXYZ(e.p, px, py, pz);
        if (!havePos) return;

        float yaw = 0.f;
        if constexpr (requires{ e.yaw; }) yaw = (float)e.yaw;

        uint8_t hp = 255, will = 255;
        if constexpr (requires{ e.current_health; e.max_health; }) hp = ToU8_FromCurMax((uint32_t)e.current_health, (uint32_t)e.max_health, 255);
        else if constexpr (requires{ e.health; }) hp = ToU8_01Or255(e.health, 255);

        if constexpr (requires{ e.current_will; e.max_will; }) will = ToU8_FromCurMax((uint32_t)e.current_will, (uint32_t)e.max_will, 255);
        else if constexpr (requires{ e.will; }) will = ToU8_01Or255(e.will, 255);

        out[id] = MiniT{ px,py,pz,yaw,hp,will };
        };

    if constexpr (requires{ snap.entity_states; }) { for (const auto& it : snap.entity_states) pushOne(it); return true; }
    else if constexpr (requires{ snap.entities; }) { for (const auto& it : snap.entities) pushOne(it); return true; }
    else if constexpr (requires{ snap.entityStates; }) { for (const auto& it : snap.entityStates) pushOne(it); return true; }
    return false;
}

// Fast legacy decode (float triplets, Y-up)
static bool DecodeSnapshotFast(const uint8_t* body, size_t blen, std::unordered_map<uint32_t, MiniT>& out) {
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

        out[id] = MiniT{ px,py,pz,yaw,hp8,will8 };
    }
    return true;
}

static void PrintSnapshotSample_(const std::unordered_map<uint32_t, MiniT>& ents) {
    const uint64_t now = NowMs();
    const uint64_t last = g_lastSnapPrintMs.load(std::memory_order_relaxed);
    if (last != 0 && (now - last) < 500) return;
    g_lastSnapPrintMs.store(now, std::memory_order_relaxed);

    std::lock_guard<std::mutex> lk(g_rxPrintMtx);
    std::printf("[snap] decoded ents=%zu", ents.size());
    if (!ents.empty()) {
        auto it = ents.begin();
        const auto& e = it->second;
        std::printf(" sample{id=%u pos=(%.2f,%.2f,%.2f) yaw=%.2f hp=%u will=%u}",
            it->first, e.px, e.py, e.pz, e.yaw, (unsigned)e.hp, (unsigned)e.will);
    }
    std::printf("\n");
}

// =======================================================
// Input / rate limiting
// =======================================================
struct TokenBucket {
    double rate_per_s{ 30.0 }, burst{ 8.0 }, tokens{ 1.0 };
    std::chrono::steady_clock::time_point last = std::chrono::steady_clock::now();

    bool consume(double n = 1.0) {
        auto now = std::chrono::steady_clock::now();
        double dt = std::chrono::duration<double>(now - last).count();
        last = now;

        tokens = std::min(burst, tokens + dt * rate_per_s);
        if (tokens >= n) { tokens -= n; return true; }
        return false;
    }
};

struct ClientRuntime {
    std::unordered_map<uint32_t, MiniT> ents;
    std::atomic<uint64_t> my_id{ 0 };
    uint32_t input_seq{ 0 };

    TokenBucket moveLimiter{ 30.0,8.0,1.0 };
    TokenBucket turnLimiter{ 90.0,12.0,1.0 };
    TokenBucket actionLimiter{ 15.0,6.0,1.0 };
};

// Aim from yaw (Y-up, forward +Z at yaw=0)
static inline void ComputeAimXZFromYaw(float yaw, float& outAx, float& outAz) {
    outAx = std::sinf(yaw);
    outAz = std::cosf(yaw);
    const float len = std::sqrt(outAx * outAx + outAz * outAz);
    if (len > 1e-4f) { outAx /= len; outAz /= len; }
    else { outAx = 0; outAz = 1; }
}

// =======================================================
// NetClient wrapper (keeps your ClientTransport path)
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
        std::uint16_t port{ 10102 };
        std::array<std::uint8_t, 16> sessionSid{}; bool hasSessionSid{ false };
        ClientHelloBody hello{};
        bool use_background_poll{ true };
        bool use_tx_thread{ true };
        std::uint32_t connect_timeout_ms{ 1500 };
    };

    class NetClient final {
    public:
        using RawHookFn = void(*)(void* user, const std::uint8_t* bytes, size_t len);

        explicit NetClient(::RiftClientDispatch::IHandlers& handlers) : handlers_(handlers) {}
        ~NetClient() { Disconnect(); }

        NetClient(const NetClient&) = delete;
        NetClient& operator=(const NetClient&) = delete;

        void SetRawHook(RawHookFn fn, void* user) { raw_hook_ = fn; raw_hook_user_ = user; }

        bool Connect(const ClientConfig& cfg) {
            Disconnect();
            cfg_ = cfg;

            if (!transport_.init(cfg_.host.c_str(), cfg_.port))
                return false;

            const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(cfg_.connect_timeout_ms);
            std::vector<RFAlpha::Net::ConnEvent> evs;

            while (!transport_.is_connected() && std::chrono::steady_clock::now() < deadline) {
                transport_.pump(1);
                transport_.drain_conn_events(evs);
                for (const auto& e : evs) {
                    if (e.type == RFAlpha::Net::ConnEvent::Type::Connected) {
                        // ok
                    }
                    else if (e.type == RFAlpha::Net::ConnEvent::Type::ConnectFailed) {
                        Disconnect();
                        return false;
                    }
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }

            if (!transport_.is_connected()) {
                Disconnect();
                return false;
            }

            SendJoinRequest_();
            return true;
        }

        void Disconnect() { transport_.shutdown(); }
        bool IsConnected() const noexcept { return transport_.is_connected(); }

        void DispatchInbox() {
            transport_.pump(0);

            std::vector<RFAlpha::Net::ConnEvent> evs;
            transport_.drain_conn_events(evs);
            for (const auto& e : evs) {
                if (e.type == RFAlpha::Net::ConnEvent::Type::Disconnected) {
                    // optional log
                }
            }

            std::vector<RFAlpha::Net::Packet> pkts;
            transport_.drain_packets(pkts);
            for (auto& pkt : pkts) {
                if (pkt.bytes.empty()) continue;
                if (raw_hook_) raw_hook_(raw_hook_user_, pkt.bytes.data(), pkt.bytes.size());
                (void)::RiftClientDispatch::DispatchAll(handlers_, pkt.bytes.data(), pkt.bytes.size());
            }
        }

        void SendRawFrame(RWire::Kind kind, const void* body, std::uint32_t blen, bool priority) {
            std::vector<std::uint8_t> out;
            out.reserve((size_t)RWire::kHeaderLenOffset + (size_t)blen);

            RWire::Header hdr{ (std::uint16_t)kind, RWire::kVersion, blen };
            RWire::PackHeader(out, hdr);

            if (blen && body) {
                const auto* p = static_cast<const std::uint8_t*>(body);
                out.insert(out.end(), p, p + blen);
            }

            const auto conn = transport_.conn_id();
            if (priority) (void)transport_.send_fast(conn, out);
            else          (void)transport_.send(conn, out);
        }

        template<class Msg>
        void Send(const Msg& m, bool priority = false) {
            std::vector<std::uint8_t> frame = ::RiftHandler::Pack(m);
            const auto conn = transport_.conn_id();
            if (priority) (void)transport_.send_fast(conn, frame);
            else          (void)transport_.send(conn, frame);
        }

    private:
        void SendJoinRequest_() {
            C2S::C2S_JoinRequestMsg join{};
            join.client_timestamp_ms = (std::uint64_t)SDL_GetTicks64();
            Send(join, true);
        }

        ::RiftClientDispatch::IHandlers& handlers_;
        ClientConfig cfg_{};
        RFAlpha::Net::ClientTransport transport_{};
        RawHookFn raw_hook_{ nullptr };
        void* raw_hook_user_{ nullptr };
    };

} // namespace RiftForgedAlpha

// =======================================================
// Gameplay input sends (Y-up vectors)
// =======================================================
static void SendMovementRawWithFlags(RiftForgedAlpha::NetClient& net, ClientRuntime& st,
    float strafe, float forward, float aimX, float aimZ, bool sprint)
{
    if (!st.moveLimiter.consume()) return;

    C2S::C2S_MovementInputMsg msg{};
    msg.client_timestamp_ms = (std::uint64_t)SDL_GetTicks64();
    msg.input_sequence = ++st.input_seq;

    // Use the struct fields from c2s_messages.hpp
    msg.local_direction_intent.x = strafe;
    msg.local_direction_intent.y = 0.0f;
    msg.local_direction_intent.z = forward;

    msg.aim_direction.x = aimX;
    msg.aim_direction.y = 0.0f;
    msg.aim_direction.z = aimZ;

    msg.is_sprinting = sprint ? 1 : 0;

    // Now call the standard Send() which prepends the RWire header
    net.Send(msg, false);
}

static void SendBasicAttack(RiftForgedAlpha::NetClient& net, ClientRuntime& st) {
    if (!st.actionLimiter.consume()) return;
    C2S::C2S_BasicAttackIntentMsg a{};
    a.client_timestamp_ms = (uint64_t)SDL_GetTicks64();
    net.Send(a, true);
}
static C2S::C2S_RiftStepDirectionalIntent ClassifyRiftStepIntent(float localRight, float localForward)
{
    constexpr float dead = 0.20f;

    const float ax = std::fabs(localRight);
    const float az = std::fabs(localForward);

    if (ax < dead && az < dead)
        return C2S::C2S_RiftStepDirectionalIntent::Default_Backward;

    // Dominant axis wins; ties go to forward/back to keep it stable.
    if (az >= ax)
        return (localForward >= 0.0f)
        ? C2S::C2S_RiftStepDirectionalIntent::Intentional_Forward
        : C2S::C2S_RiftStepDirectionalIntent::Intentional_Backward;

    return (localRight >= 0.0f)
        ? C2S::C2S_RiftStepDirectionalIntent::Intentional_Right
        : C2S::C2S_RiftStepDirectionalIntent::Intentional_Left;
}

static void SendRiftStepIntent(RiftForgedAlpha::NetClient& net, ClientRuntime& st)
{
    if (!st.actionLimiter.consume()) return;

    float localRight = 0.0f;
    float localForward = 0.0f;

    const Uint8* ks = SDL_GetKeyboardState(nullptr);
    localRight = (ks[SDL_SCANCODE_D] ? 1.0f : 0.0f) - (ks[SDL_SCANCODE_A] ? 1.0f : 0.0f);
    localForward = (ks[SDL_SCANCODE_W] ? 1.0f : 0.0f) - (ks[SDL_SCANCODE_S] ? 1.0f : 0.0f);

    C2S::C2S_RiftStepActivationMsg a{};
    a.client_timestamp_ms = (std::uint64_t)SDL_GetTicks64();
    a.directional_intent = ClassifyRiftStepIntent(localRight, localForward);

    //// Optional: only if you truly have a valid world target to hint.
    //if (st.hasRiftStepHintTarget) {
    //    a.flags |= C2S::C2S_RiftStepActivationMsg::RSF_HAS_HINT_TARGET;
    //    a.client_hint_target = st.riftStepHintTarget; // RF::Vec3
    //}
    //msg.intent = RiftAbilities::AID_Riftstep;
    net.Send(a, true); // keep reliable if this is an ability activation
}

// =======================================================
// Raw packet hook
// =======================================================
struct RawHookCtx { ClientRuntime* rt{}; };

static void OnRawPacket(void* user, const uint8_t* bytes, size_t len) {
    auto* ctx = static_cast<RawHookCtx*>(user);
    if (!ctx || !ctx->rt || !bytes || len < 8) return;

    const ParsedHeader ph = TryParseHeaderBoth(bytes, len);
    if (!ph.ok) return;

    if (ph.kind < g_rxKindCounts.size()) g_rxKindCounts[ph.kind].fetch_add(1, std::memory_order_relaxed);
    else g_rxOtherCounts.fetch_add(1, std::memory_order_relaxed);

    const bool isSnap = (ph.kind == (uint16_t)RWire::Kind::S2C_Snapshot);
    int budget = g_rxVerboseBudget.load(std::memory_order_relaxed);
    if (isSnap || budget > 0) {
        if (!isSnap) g_rxVerboseBudget.fetch_sub(1, std::memory_order_relaxed);
        RxPrintHeader_(ph, len);
    }
    RxSummaryTick_();

    const uint8_t* body = bytes + ph.body_off;
    const size_t blen = (size_t)ph.length;

    if (ph.kind == (uint16_t)RWire::Kind::S2C_Snapshot) {
        bool ok = false;
        S2C::S2C_Snapshot snap{};
        if (RWire::UnpackBody(body, blen, snap)) ok = SnapshotToMiniMap(snap, ctx->rt->ents);
        else ok = DecodeSnapshotFast(body, blen, ctx->rt->ents);

        if (ok) PrintSnapshotSample_(ctx->rt->ents);
        return;
    }

    if (ph.kind == (uint16_t)RWire::Kind::S2C_JoinSuccess) {
        S2C::S2C_JoinSuccess js{};
        if (RWire::UnpackBody(body, blen, js)) {
            uint32_t id = 0;
            if constexpr (requires{ js.player_entity_id; }) id = ToU32Id(js.player_entity_id);
            if (id) ctx->rt->my_id.store(id, std::memory_order_release);
        }
        return;
    }
}

// =======================================================
// Client dispatch handlers (noop; raw hook does our debugging)
// =======================================================
namespace RiftClientDispatch {
    struct NoopHandlers : IHandlers {
        void On(const RiftHandler::S2C::S2C_Pong& m) override { (void)m; }
        void On(const RiftHandler::S2C::S2C_JoinSuccess& m) override { (void)m; }
        void On(const RiftHandler::S2C::S2C_JoinFailed& m) override { (void)m; }
        void On(const RiftHandler::S2C::S2C_ResourceUpdate& m) override { (void)m; }
        void On(const RiftHandler::S2C::S2C_ActionAccepted& m) override { (void)m; }
        void On(const RiftHandler::S2C::S2C_ActionFailed& m) override { (void)m; }
        void On(const RiftHandler::S2C::S2C_Snapshot& m) override { (void)m; }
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
}

// =======================================================
// DX11 helpers (swapchain + ui2d + sky/terrain immediate pass)
// =======================================================
static inline uint32_t RGBA(uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) {
    return (uint32_t(a) << 24) | (uint32_t(b) << 16) | (uint32_t(g) << 8) | uint32_t(r);
}

// Column-major M*v
static inline void mulMtxVecCM(const float* M, float x, float y, float z, float w, float out[4]) {
    out[0] = M[0] * x + M[4] * y + M[8] * z + M[12] * w;
    out[1] = M[1] * x + M[5] * y + M[9] * z + M[13] * w;
    out[2] = M[2] * x + M[6] * y + M[10] * z + M[14] * w;
    out[3] = M[3] * x + M[7] * y + M[11] * z + M[15] * w;
}

static inline void MatMulCM(float out[16], const float A[16], const float B[16]) {
    // out = A * B, all column-major, vectors are column vectors.
    float r[16]{};
    for (int c = 0; c < 4; ++c) {
        for (int rrow = 0; rrow < 4; ++rrow) {
            r[c * 4 + rrow] =
                A[0 * 4 + rrow] * B[c * 4 + 0] +
                A[1 * 4 + rrow] * B[c * 4 + 1] +
                A[2 * 4 + rrow] * B[c * 4 + 2] +
                A[3 * 4 + rrow] * B[c * 4 + 3];
        }
    }
    std::memcpy(out, r, sizeof(r));
}

static inline void PerspectiveFovLH_CM(float out[16], float fovY, float aspect, float zn, float zf) {
    std::memset(out, 0, 16 * sizeof(float));
    const float yScale = 1.0f / std::tanf(fovY * 0.5f);
    const float xScale = yScale / std::max(1e-6f, aspect);
    out[0] = xScale;
    out[5] = yScale;
    out[10] = zf / (zf - zn);
    out[11] = 1.0f;
    out[14] = (-zn * zf) / (zf - zn);
    out[15] = 0.0f;
}

static inline void LookAtLH_CM(float out[16],
    float eyeX, float eyeY, float eyeZ,
    float atX, float atY, float atZ,
    float upX, float upY, float upZ)
{
    auto norm3 = [](float& x, float& y, float& z) {
        float l = std::sqrt(x * x + y * y + z * z);
        if (l > 1e-8f) { x /= l; y /= l; z /= l; }
        };

    float zx = atX - eyeX, zy = atY - eyeY, zz = atZ - eyeZ;
    norm3(zx, zy, zz);

    float xx = upY * zz - upZ * zy;
    float xy = upZ * zx - upX * zz;
    float xz = upX * zy - upY * zx;
    norm3(xx, xy, xz);

    float yx = zy * xz - zz * xy;
    float yy = zz * xx - zx * xz;
    float yz = zx * xy - zy * xx;

    // Column-major view matrix
    out[0] = xx; out[1] = yx; out[2] = zx; out[3] = 0.0f;
    out[4] = xy; out[5] = yy; out[6] = zy; out[7] = 0.0f;
    out[8] = xz; out[9] = yz; out[10] = zz; out[11] = 0.0f;
    out[12] = -(xx * eyeX + xy * eyeY + xz * eyeZ);
    out[13] = -(yx * eyeX + yy * eyeY + yz * eyeZ);
    out[14] = -(zx * eyeX + zy * eyeY + zz * eyeZ);
    out[15] = 1.0f;
}

static bool WorldToScreen(const RMath::RVec3& wp, const float* view, const float* proj,
    float vpW, float vpH, float& sx, float& sy)
{
    float v[4]; mulMtxVecCM(view, wp.x, wp.y, wp.z, 1.0f, v);
    float c[4]; mulMtxVecCM(proj, v[0], v[1], v[2], v[3], c);
    if (c[3] <= 0.00001f) return false;
    const float invW = 1.0f / c[3];
    const float ndcX = c[0] * invW;
    const float ndcY = c[1] * invW;
    sx = (ndcX * 0.5f + 0.5f) * vpW;
    sy = (-ndcY * 0.5f + 0.5f) * vpH;
    return true;
}

struct Dx11Ctx {
    HWND hwnd{};
    int w{ 1280 }, h{ 720 };

    ComPtr<ID3D11Device> dev;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<IDXGISwapChain> sc;
    ComPtr<ID3D11RenderTargetView> rtv;
    ComPtr<ID3D11Texture2D> dsTex;
    ComPtr<ID3D11DepthStencilView> dsv;

    bool init(HWND hWnd, int width, int height) {
        hwnd = hWnd; w = width; h = height;

        DXGI_SWAP_CHAIN_DESC sd{};
        sd.BufferCount = 2;
        sd.BufferDesc.Width = (UINT)w;
        sd.BufferDesc.Height = (UINT)h;
        sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        sd.OutputWindow = hwnd;
        sd.SampleDesc.Count = 1;
        sd.Windowed = TRUE;
        sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

        UINT flags = 0;
#if defined(_DEBUG)
        flags |= D3D11_CREATE_DEVICE_DEBUG;
#endif
        D3D_FEATURE_LEVEL fls[] = { D3D_FEATURE_LEVEL_11_0 };
        D3D_FEATURE_LEVEL outFL{};

        HRESULT hr = D3D11CreateDeviceAndSwapChain(
            nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags,
            fls, 1, D3D11_SDK_VERSION,
            &sd, sc.GetAddressOf(), dev.GetAddressOf(), &outFL, ctx.GetAddressOf());

        if (FAILED(hr)) return false;
        return resize(w, h);
    }

    bool resize(int width, int height) {
        w = std::max(1, width);
        h = std::max(1, height);

        if (ctx) ctx->OMSetRenderTargets(0, nullptr, nullptr);
        rtv.Reset();
        dsv.Reset();
        dsTex.Reset();

        HRESULT hr = sc->ResizeBuffers(0, (UINT)w, (UINT)h, DXGI_FORMAT_UNKNOWN, 0);
        if (FAILED(hr)) return false;

        ComPtr<ID3D11Texture2D> bb;
        hr = sc->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)bb.GetAddressOf());
        if (FAILED(hr)) return false;

        hr = dev->CreateRenderTargetView(bb.Get(), nullptr, rtv.GetAddressOf());
        if (FAILED(hr)) return false;

        D3D11_TEXTURE2D_DESC dsd{};
        dsd.Width = (UINT)w;
        dsd.Height = (UINT)h;
        dsd.MipLevels = 1;
        dsd.ArraySize = 1;
        dsd.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
        dsd.SampleDesc.Count = 1;
        dsd.Usage = D3D11_USAGE_DEFAULT;
        dsd.BindFlags = D3D11_BIND_DEPTH_STENCIL;

        hr = dev->CreateTexture2D(&dsd, nullptr, dsTex.GetAddressOf());
        if (FAILED(hr)) return false;

        hr = dev->CreateDepthStencilView(dsTex.Get(), nullptr, dsv.GetAddressOf());
        if (FAILED(hr)) return false;

        D3D11_VIEWPORT vp{};
        vp.TopLeftX = 0.0f; vp.TopLeftY = 0.0f;
        vp.Width = (float)w; vp.Height = (float)h;
        vp.MinDepth = 0.0f; vp.MaxDepth = 1.0f;
        ctx->RSSetViewports(1, &vp);

        return true;
    }

    void beginFrame(float r, float g, float b, float a) {
        const float clear[4] = { r,g,b,a };
        ctx->OMSetRenderTargets(1, rtv.GetAddressOf(), dsv.Get());
        ctx->ClearRenderTargetView(rtv.Get(), clear);
        ctx->ClearDepthStencilView(dsv.Get(), D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1.0f, 0);
    }

    void present(bool vsync = false) {
        sc->Present(vsync ? 1u : 0u, 0u);
    }
};

// ======================= UI2D (DX11 rectangles) =======================
namespace ui2d {
    struct UIVertex { float x, y, z; float r, g, b, a; };
    struct CBMVP { float mvp[16]; };

    static ComPtr<ID3D11VertexShader>  g_vs;
    static ComPtr<ID3D11PixelShader>   g_ps;
    static ComPtr<ID3D11InputLayout>   g_il;
    static ComPtr<ID3D11Buffer>        g_cbMVP;
    static ComPtr<ID3D11Buffer>        g_vb;
    static ComPtr<ID3D11Buffer>        g_ib;
    static ComPtr<ID3D11BlendState>    g_bsAlpha;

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
        HRESULT hr = D3DCompile(src, (UINT)std::strlen(src), nullptr, nullptr, nullptr,
            entry, target, flags, 0, blob.GetAddressOf(), err.GetAddressOf());
        if (FAILED(hr) && err) {
            spdlog::error("ui2d D3DCompile {} {}: {}", entry, target, (const char*)err->GetBufferPointer());
        }
        return hr;
    }

    static void Init(ID3D11Device* dev) {
        if (g_vs) return;

        ComPtr<ID3DBlob> vsb, psb;
        if (FAILED(Compile(VS_SRC, "main", "vs_5_0", vsb))) return;
        if (FAILED(Compile(PS_SRC, "main", "ps_5_0", psb))) return;

        if (FAILED(dev->CreateVertexShader(vsb->GetBufferPointer(), vsb->GetBufferSize(), nullptr, g_vs.GetAddressOf()))) return;
        if (FAILED(dev->CreatePixelShader(psb->GetBufferPointer(), psb->GetBufferSize(), nullptr, g_ps.GetAddressOf()))) return;

        D3D11_INPUT_ELEMENT_DESC ild[] = {
            { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT,    0, 0,  D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "COLOR",    0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        };
        if (FAILED(dev->CreateInputLayout(ild, _countof(ild),
            vsb->GetBufferPointer(), vsb->GetBufferSize(),
            g_il.GetAddressOf()))) return;

        D3D11_BUFFER_DESC cbd{};
        cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        cbd.ByteWidth = sizeof(CBMVP);
        cbd.Usage = D3D11_USAGE_DYNAMIC;
        cbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        dev->CreateBuffer(&cbd, nullptr, g_cbMVP.GetAddressOf());

        D3D11_BUFFER_DESC vbd{};
        vbd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        vbd.ByteWidth = sizeof(UIVertex) * 4;
        vbd.Usage = D3D11_USAGE_DYNAMIC;
        vbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        dev->CreateBuffer(&vbd, nullptr, g_vb.GetAddressOf());

        D3D11_BUFFER_DESC ibd{};
        ibd.BindFlags = D3D11_BIND_INDEX_BUFFER;
        ibd.ByteWidth = sizeof(uint16_t) * 6;
        ibd.Usage = D3D11_USAGE_IMMUTABLE;
        uint16_t idx[6] = { 0,1,2, 0,2,3 };
        D3D11_SUBRESOURCE_DATA initIdx{ idx, 0, 0 };
        dev->CreateBuffer(&ibd, &initIdx, g_ib.GetAddressOf());

        D3D11_BLEND_DESC bd{};
        bd.RenderTarget[0].BlendEnable = TRUE;
        bd.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA;
        bd.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
        bd.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
        bd.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
        bd.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
        bd.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
        bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        dev->CreateBlendState(&bd, g_bsAlpha.GetAddressOf());
    }

    static void SetContext(ID3D11DeviceContext* ctx, int scrW, int scrH) {
        g_ctx = ctx;
        g_scrW = scrW;
        g_scrH = scrH;
        if (!g_ctx || !g_cbMVP) return;

        // Ortho in pixel space, column-major
        CBMVP cb{};
        const float L = 0.0f, R = float(scrW);
        const float T = 0.0f, B = float(scrH);
        const float zn = 0.0f, zf = 1.0f;

        float m[16]{};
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
        ID3D11Buffer* vb = g_vb.Get();
        g_ctx->IASetInputLayout(g_il.Get());
        g_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        g_ctx->IASetVertexBuffers(0, 1, &vb, &stride, &offset);
        g_ctx->IASetIndexBuffer(g_ib.Get(), DXGI_FORMAT_R16_UINT, 0);

        g_ctx->VSSetShader(g_vs.Get(), nullptr, 0);
        g_ctx->PSSetShader(g_ps.Get(), nullptr, 0);
        g_ctx->VSSetConstantBuffers(0, 1, g_cbMVP.GetAddressOf());

        float bf[4] = { 0,0,0,0 };
        g_ctx->OMSetBlendState(g_bsAlpha.Get(), bf, 0xffffffff);
        g_ctx->RSSetState(nullptr);
        g_ctx->OMSetDepthStencilState(nullptr, 0);
        g_ctx->DrawIndexed(6, 0, 0);
    }
} // namespace ui2d

static inline void DrawRect2D(float x, float y, float w, float h, uint32_t color) { ui2d::DrawRect(x, y, w, h, color); }
static inline void DrawBar2D(float x, float y, float w, float h, float frac, uint32_t back, uint32_t fill) {
    frac = std::clamp(frac, 0.0f, 1.0f);
    DrawRect2D(x, y, w, h, back);
    DrawRect2D(x, y, w * frac, h, fill);
}

// ===============================================================
// Terrain loader (RAW32 float tiles) + simple sky/terrain shaders
// ===============================================================
struct TileKey { int x{}, y{}; bool operator==(const TileKey& o)const { return x == o.x && y == o.y; } };
struct TileKeyHash { size_t operator()(const TileKey& k) const noexcept { return (size_t(uint32_t(k.x)) << 1) ^ size_t(uint32_t(k.y) * 0x9e3779b1u); } };

struct TerrainCfg {
    std::string root = "Terrains";
    int   res = 4096;
    float mps = 1.0f;
    std::string pattern = "hm_{x}_{y}.raw";
    float heightRange = 1.0f;
    float heightOffset = -12.5;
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

static bool parseXY(const TerrainCfg& /*cfg*/, const std::string& stem, int& x, int& y) {
    {
        std::regex re(R"(.*?x(-?\d+)[\-_]?y(-?\d+).*)", std::regex::icase); std::smatch m;
        if (std::regex_match(stem, m, re)) { x = std::stoi(m[1]); y = std::stoi(m[2]); return true; }
    }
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
        if (std::strncmp(argv[i], "--fliprows", 10) == 0)   g_flipRows = true;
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
    float originX = 0, originZ = 0;      // world X and Z origin for this tile
    std::vector<float> h;
    float hScale = 1.0f;
    float hOffset = 0.0f;
};

static std::optional<FloatTile> loadRAW32(const TerrainCfg& cfg, const TileKey& k, const fs::path& file) {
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
    t.originZ = float(k.y) * float(t.H) * t.mps;

    float rmin = std::numeric_limits<float>::max();
    float rmax = -std::numeric_limits<float>::max();
    for (float v : t.h) { rmin = std::min(rmin, v); rmax = std::max(rmax, v); }
    bool looksNormalized = (rmin >= -0.01f && rmax <= 1.01f);
    t.hScale = looksNormalized ? cfg.heightRange : 1.0f;
    t.hOffset = cfg.heightOffset;

    spdlog::info("[terrain] RAW32 loaded '{}' ({}x{}) raw=[{},{}] scale={} off={}",
        file.string(), t.W, t.H, rmin, rmax, t.hScale, t.hOffset);

    return t;
}

static std::vector<FloatTile> g_tiles;

namespace simpledx {

    struct VSConstants { float mvp[16]; };

    static HRESULT Compile(const char* src, const char* entry, const char* target, ComPtr<ID3DBlob>& blob) {
        UINT flags = D3DCOMPILE_ENABLE_STRICTNESS;
#if defined(_DEBUG)
        flags |= D3DCOMPILE_DEBUG | D3DCOMPILE_SKIP_OPTIMIZATION;
#else
        flags |= D3DCOMPILE_OPTIMIZATION_LEVEL3;
#endif
        ComPtr<ID3DBlob> err;
        HRESULT hr = D3DCompile(src, (UINT)std::strlen(src), nullptr, nullptr, nullptr,
            entry, target, flags, 0, blob.GetAddressOf(), err.GetAddressOf());
        if (FAILED(hr) && err) spdlog::error("D3DCompile {} {}: {}", entry, target, (const char*)err->GetBufferPointer());
        return hr;
    }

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

    static ComPtr<ID3D11VertexShader> g_vsTerrain, g_vsSky;
    static ComPtr<ID3D11PixelShader>  g_psTerrain, g_psSky;
    static ComPtr<ID3D11InputLayout>  g_ilPosNorm, g_ilSky;
    static ComPtr<ID3D11Buffer>       g_cbVS;
    static ComPtr<ID3D11Buffer>       g_vbTerrain, g_ibTerrain;
    static UINT                       g_terrainIndexCount = 0;

    static ComPtr<ID3D11RasterizerState> g_rsCullBack, g_rsCullNone;
    static ComPtr<ID3D11DepthStencilState> g_dssLess, g_dssOff;
    static ComPtr<ID3D11Buffer>       g_vbSky;
    static UINT                       g_skyVertCount = 36;
    static bool                       g_ready = false;

    static const float SKY_CUBE_POS[36 * 3] = {
         1,-1,-1, 1, 1,-1, 1, 1, 1,   1,-1,-1, 1, 1, 1, 1,-1, 1,
        -1,-1,-1,-1,-1, 1,-1, 1, 1,  -1,-1,-1,-1, 1, 1,-1, 1,-1,
        -1, 1,-1, 1, 1,-1, 1, 1, 1,  -1, 1,-1, 1, 1, 1,-1, 1, 1,
        -1,-1,-1,-1,-1, 1, 1,-1, 1,  -1,-1,-1, 1,-1, 1, 1,-1,-1,
        -1,-1, 1, 1,-1, 1, 1, 1, 1,  -1,-1, 1, 1, 1, 1,-1, 1, 1,
        -1,-1,-1,-1, 1,-1, 1, 1,-1,  -1,-1,-1, 1, 1,-1, 1,-1,-1
    };

    struct VTerrain { float x, y, z; float nx, ny, nz; };

    static void BuildTerrainVBIB(const FloatTile& t, ID3D11Device* dev, int stride) {
        auto H = [&](int x, int z)->float {
            x = std::clamp(x, 0, t.W - 1);
            z = std::clamp(z, 0, t.H - 1);
            int rz = g_flipRows ? (t.H - 1 - z) : z;
            float raw = t.h[(size_t)rz * (size_t)t.W + (size_t)x];
            return t.hOffset + raw * t.hScale;
            };

        const int VX = 1 + (t.W - 1) / stride;
        const int VZ = 1 + (t.H - 1) / stride;
        std::vector<VTerrain> verts; verts.reserve((size_t)VX * (size_t)VZ);

        const float dx = float(stride) * t.mps;
        const float dz = float(stride) * t.mps;

        for (int j = 0; j < VZ; ++j) {
            int zz = j * stride;
            for (int i = 0; i < VX; ++i) {
                int xx = i * stride;

                float wx = t.originX + xx * t.mps;
                float wz = t.originZ + zz * t.mps;

                float hC = H(xx, zz);
                float hL = H(xx - stride, zz);
                float hR = H(xx + stride, zz);
                float hD = H(xx, zz - stride);
                float hU = H(xx, zz + stride);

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
                idx.push_back(v0); idx.push_back(v1); idx.push_back(v2);
                idx.push_back(v1); idx.push_back(v3); idx.push_back(v2);
            }
        }
        g_terrainIndexCount = (UINT)idx.size();

        D3D11_BUFFER_DESC vb{};
        vb.ByteWidth = (UINT)(verts.size() * sizeof(VTerrain));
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

        spdlog::info("[terrain] built VB/IB: verts={} idx={}", (unsigned)verts.size(), (unsigned)idx.size());
    }

    static void BuildSkyVB(ID3D11Device* dev) {
        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth = sizeof(SKY_CUBE_POS);
        bd.Usage = D3D11_USAGE_DEFAULT;
        bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        D3D11_SUBRESOURCE_DATA init{ (const void*)SKY_CUBE_POS, 0, 0 };
        dev->CreateBuffer(&bd, &init, g_vbSky.ReleaseAndGetAddressOf());
    }

    static void Init(ID3D11Device* dev) {
        if (g_ready) return;

        ComPtr<ID3DBlob> vsbT, psbT, vsbS, psbS;
        if (FAILED(Compile(VS_TERRAIN_SRC, "main", "vs_5_0", vsbT))) return;
        if (FAILED(Compile(PS_TERRAIN_SRC, "main", "ps_5_0", psbT))) return;
        if (FAILED(Compile(VS_SKY_SRC, "main", "vs_5_0", vsbS))) return;
        if (FAILED(Compile(PS_SKY_SRC, "main", "ps_5_0", psbS))) return;

        if (FAILED(dev->CreateVertexShader(vsbT->GetBufferPointer(), vsbT->GetBufferSize(), nullptr, g_vsTerrain.ReleaseAndGetAddressOf()))) return;
        if (FAILED(dev->CreatePixelShader(psbT->GetBufferPointer(), psbT->GetBufferSize(), nullptr, g_psTerrain.ReleaseAndGetAddressOf()))) return;
        if (FAILED(dev->CreateVertexShader(vsbS->GetBufferPointer(), vsbS->GetBufferSize(), nullptr, g_vsSky.ReleaseAndGetAddressOf()))) return;
        if (FAILED(dev->CreatePixelShader(psbS->GetBufferPointer(), psbS->GetBufferSize(), nullptr, g_psSky.ReleaseAndGetAddressOf()))) return;

        D3D11_INPUT_ELEMENT_DESC ilT[] = {
            { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0,  D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "NORMAL",   0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        };
        if (FAILED(dev->CreateInputLayout(ilT, _countof(ilT), vsbT->GetBufferPointer(), vsbT->GetBufferSize(), g_ilPosNorm.ReleaseAndGetAddressOf()))) return;

        D3D11_INPUT_ELEMENT_DESC ilS[] = {
            { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0,  D3D11_INPUT_PER_VERTEX_DATA, 0 },
        };
        if (FAILED(dev->CreateInputLayout(ilS, _countof(ilS), vsbS->GetBufferPointer(), vsbS->GetBufferSize(), g_ilSky.ReleaseAndGetAddressOf()))) return;

        D3D11_BUFFER_DESC cbd{};
        cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        cbd.ByteWidth = sizeof(VSConstants);
        cbd.Usage = D3D11_USAGE_DYNAMIC;
        cbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        dev->CreateBuffer(&cbd, nullptr, g_cbVS.ReleaseAndGetAddressOf());

        D3D11_RASTERIZER_DESC rs{};
        rs.FillMode = D3D11_FILL_SOLID;
        rs.CullMode = D3D11_CULL_BACK;
        rs.DepthClipEnable = TRUE;
        rs.FrontCounterClockwise = TRUE; // CW front (matches our grid indices)
        dev->CreateRasterizerState(&rs, g_rsCullBack.ReleaseAndGetAddressOf());
        rs.CullMode = D3D11_CULL_NONE;
        dev->CreateRasterizerState(&rs, g_rsCullNone.ReleaseAndGetAddressOf());

        D3D11_DEPTH_STENCIL_DESC dss{};
        dss.DepthEnable = TRUE;
        dss.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
        dss.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
        dev->CreateDepthStencilState(&dss, g_dssLess.ReleaseAndGetAddressOf());
        dss.DepthEnable = FALSE;
        dss.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
        dss.DepthFunc = D3D11_COMPARISON_ALWAYS;
        dev->CreateDepthStencilState(&dss, g_dssOff.ReleaseAndGetAddressOf());

        BuildSkyVB(dev);

        g_ready = true;
    }

    static void UpdateCB(ID3D11DeviceContext* ctx, const float mvp[16]) {
        D3D11_MAPPED_SUBRESOURCE map{};
        if (SUCCEEDED(ctx->Map(g_cbVS.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &map))) {
            VSConstants cb{};
            std::memcpy(cb.mvp, mvp, 16 * sizeof(float));
            std::memcpy(map.pData, &cb, sizeof(cb));
            ctx->Unmap(g_cbVS.Get(), 0);
        }
    }

    static void DrawSky(ID3D11DeviceContext* ctx, const float viewNoTrans[16], const float proj[16]) {
        if (!g_ready || !g_vbSky) return;

        float vp[16]; MatMulCM(vp, proj, viewNoTrans);
        UpdateCB(ctx, vp);

        UINT stride = sizeof(float) * 3, offset = 0;
        ID3D11Buffer* vb = g_vbSky.Get();

        ctx->RSSetState(g_rsCullNone.Get());
        ctx->OMSetDepthStencilState(g_dssOff.Get(), 0);

        ctx->IASetInputLayout(g_ilSky.Get());
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->IASetVertexBuffers(0, 1, &vb, &stride, &offset);

        ctx->VSSetShader(g_vsSky.Get(), nullptr, 0);
        ctx->PSSetShader(g_psSky.Get(), nullptr, 0);
        ctx->VSSetConstantBuffers(0, 1, g_cbVS.GetAddressOf());

        ctx->Draw(g_skyVertCount, 0);
    }

    static void DrawTerrain(ID3D11DeviceContext* ctx, const float view[16], const float proj[16]) {
        if (!g_ready || !g_vbTerrain || !g_ibTerrain || g_terrainIndexCount == 0) return;

        float vp[16]; MatMulCM(vp, proj, view);
        UpdateCB(ctx, vp);

        UINT stride = sizeof(VTerrain), offset = 0;
        ID3D11Buffer* vb = g_vbTerrain.Get();
        ctx->RSSetState(g_rsCullBack.Get());
        ctx->OMSetDepthStencilState(g_dssLess.Get(), 0);

        ctx->IASetInputLayout(g_ilPosNorm.Get());
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->IASetVertexBuffers(0, 1, &vb, &stride, &offset);
        ctx->IASetIndexBuffer(g_ibTerrain.Get(), DXGI_FORMAT_R32_UINT, 0);

        ctx->VSSetShader(g_vsTerrain.Get(), nullptr, 0);
        ctx->PSSetShader(g_psTerrain.Get(), nullptr, 0);
        ctx->VSSetConstantBuffers(0, 1, g_cbVS.GetAddressOf());

        ctx->DrawIndexed(g_terrainIndexCount, 0, 0);
        ctx->VSSetShader(nullptr, nullptr, 0);
        ctx->PSSetShader(nullptr, nullptr, 0);
        ID3D11Buffer* nullCB = nullptr;
        ctx->VSSetConstantBuffers(0, 1, &nullCB);
        ctx->OMSetDepthStencilState(nullptr, 0);
        ctx->RSSetState(nullptr);
    }

} // namespace simpledx

// =======================================================
// Skinned render wiring (Y-up, LH, Column-Major)
// =======================================================
struct SkinnedRenderState {
    rr::RendererDX11 rr{};
    rr::MaterialCPU  mat{};
    rr::TexSet       tex{};
    bool             ready{ false };
};

// Column-major 4x4, columns = (right, up, forward, translation)
static inline std::array<float, 16> MakeWorldCM_YUpLH(
    float px, float py, float pz,
    float yawRadians,
    float uniformScale,
    float yawOffsetRadians = 0.0f)
{
    const float y = yawRadians + yawOffsetRadians;
    const float s = uniformScale;
    const float cosY = std::cosf(y);
    const float sinY = std::sinf(y);

    // Return the Column-Major matrix: [Right, Up, Forward, Translation]
    return {
        cosY * s,  0,        -sinY * s, 0,  // Col 0
        0,         s,         0,        0,  // Col 1
        sinY * s,  0,         cosY * s, 0,  // Col 2
        px,        py,        pz,       1   // Col 3
    };
}
// Try to obtain device/context from rr::RendererDX11 without assuming exact API names.
// If your rr exposes different getters, add them here (no other behavior changes needed).
// rr_dx11.hpp exposes getDxHandles(DxHandles&). Use that. No guessing API names.
static bool RR_GetDx(rr::RendererDX11& r, rr::DxHandles& out)
{
    // getDxHandles is const, so this works on non-const too.
    return r.getDxHandles(out);
}

static ID3D11Device* RR_GetDevice(rr::RendererDX11& r)
{
    rr::DxHandles dx{};
    if (!RR_GetDx(r, dx)) return nullptr;
    return dx.dev;
}

static ID3D11DeviceContext* RR_GetContext(rr::RendererDX11& r)
{
    rr::DxHandles dx{};
    if (!RR_GetDx(r, dx)) return nullptr;
    return dx.ctx;
}

// Optional: if you also need swap/rtv/dsv in the client:
static IDXGISwapChain* RR_GetSwap(rr::RendererDX11& r)
{
    rr::DxHandles dx{};
    if (!RR_GetDx(r, dx)) return nullptr;
    return dx.swap;
}


static bool InitSkinnedRenderer(
    SkinnedRenderState& S,
    SDL_Window* win,
    int width,
    int height)
{
    if (!win) return false;

    SDL_SysWMinfo wmi{};
    SDL_VERSION(&wmi.version);
    if (!SDL_GetWindowWMInfo(win, &wmi)) return false;

    HWND hwnd = wmi.info.win.window;
    if (!hwnd) return false;

    rr::InitDX11 init{};
    init.hwnd = hwnd;
    init.width = width;
    init.height = height;

    if (!S.rr.init(init)) {
        spdlog::error("[client] rr_dx11 init failed");
        return false;
    }

    // ---- Model ----
    const fs::path exe = fs::current_path();
    const fs::path glb = exe / "data" / "models" / "superhuman_man.glb";

    if (!S.rr.loadGLB(glb)) {
        spdlog::error("[client] loadGLB failed: '{}'", glb.string());
        return false;
    }

    // ---- Rig / clips ----
    const std::string rigRoot =
        (exe / "data" / "Animations"
            / "AnimationLibrary_Godot_Standard" /*/ "clips"*/).string();

    const std::vector<std::pair<std::string, std::string>> clips = {
        { "Idle_Loop", "Idle_Loop.ozz" },
    };

    if (!S.rr.loadOzzRig(rigRoot, clips)) {
        spdlog::error("[client] loadOzzRig failed (root='{}')", rigRoot);
        return false;
    }

    // ---- Material defaults ----
    S.mat = {};
    S.mat.baseColor[0] = 1.0f;
    S.mat.baseColor[1] = 1.0f;
    S.mat.baseColor[2] = 1.0f;
    S.mat.baseColor[3] = 1.0f;

    S.ready = true;
    spdlog::info("[client] skinned renderer ready");
    return true;
}

static void DrawHUD_MyBars(const std::unordered_map<uint32_t, MiniT>& ents, uint32_t myId, uint16_t scrW, uint16_t scrH) {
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
// Render host: either rr::RendererDX11 (skinned path) or local DX swapchain.
// This is the minimal refactor to remove double frame/present/net-pump.
// =======================================================
struct RenderHost {
    enum class Backend { RR, LocalDX };

    Backend backend{ Backend::LocalDX };
    SkinnedRenderState* skin{ nullptr };

    Dx11Ctx dx{};

    ID3D11Device* dev{ nullptr };
    ID3D11DeviceContext* ctx{ nullptr };
    int w{ 0 }, h{ 0 };

    // If true, terrain/sky/ui2d will be initialized/drawn on this host.
    bool extrasOK{ false };

    bool init_rr(SkinnedRenderState& S, int width, int height) {
        backend = Backend::RR;
        skin = &S;
        w = width; h = height;

        dev = RR_GetDevice(S.rr);
        ctx = RR_GetContext(S.rr);

        extrasOK = (dev != nullptr && ctx != nullptr);
        if (!extrasOK) {
            spdlog::warn("[client] rr_dx11 device/context getters not found; terrain/sky/ui2d will be disabled unless you add getters to RR_GetDevice/RR_GetContext.");
        }
        return true;
    }

    bool init_local(HWND hwnd, int width, int height) {
        backend = Backend::LocalDX;
        skin = nullptr;
        if (!dx.init(hwnd, width, height)) return false;

        dev = dx.dev.Get();
        ctx = dx.ctx.Get();
        w = dx.w; h = dx.h;
        extrasOK = (dev != nullptr && ctx != nullptr);
        return extrasOK;
    }

    void resize(int width, int height) {
        width = std::max(1, width);
        height = std::max(1, height);

        if (backend == Backend::RR) {
            w = width; h = height;
            if (skin && skin->ready) skin->rr.resize(width, height);
            // ctx/dev may remain valid; keep pointers as-is.
        }
        else {
            dx.resize(width, height);
            w = dx.w; h = dx.h;
            dev = dx.dev.Get();
            ctx = dx.ctx.Get();
        }

        if (ctx) {
            D3D11_VIEWPORT vp{};
            vp.TopLeftX = 0.0f; vp.TopLeftY = 0.0f;
            vp.Width = (float)w; vp.Height = (float)h;
            vp.MinDepth = 0.0f; vp.MaxDepth = 1.0f;
            ctx->RSSetViewports(1, &vp);
        }
    }

    void beginFrame(const float clearRGBA[4]) {
        if (backend == Backend::RR) {
            if (skin && skin->ready) skin->rr.beginFrame(clearRGBA);
        }
        else {
            dx.beginFrame(clearRGBA[0], clearRGBA[1], clearRGBA[2], clearRGBA[3]);
        }
    }

    void endFrame(bool vsync) {
        if (backend == Backend::RR) {
            if (skin && skin->ready) skin->rr.endFrame();
        }
        else {
            dx.present(vsync);
        }
    }
};

// MAIN
int main(int argc, char** argv) {
    // CLI
    const char* host = "127.0.0.1";
    uint16_t port = 10102;
    std::string sessionGuidStr;
    bool drawTerrain = true;
    bool useRelativeMouse = true;
    bool vsync = false;
    SkinnedRenderState gSkin{};

    int winW = 1280, winH = 720;

    for (int i = 1; i < argc; ++i) {
        if (std::strncmp(argv[i], "--host=", 7) == 0) host = argv[i] + 7;
        else if (std::strncmp(argv[i], "--port=", 7) == 0) port = (uint16_t)std::atoi(argv[i] + 7);
        else if (std::strncmp(argv[i], "--session=", 10) == 0) sessionGuidStr = argv[i] + 10;
        else if (std::strncmp(argv[i], "--no-relmouse", 13) == 0) useRelativeMouse = false;
        else if (std::strncmp(argv[i], "--vsync", 7) == 0) vsync = true;
        else if (std::strncmp(argv[i], "--w=", 4) == 0) winW = std::max(320, std::atoi(argv[i] + 4));
        else if (std::strncmp(argv[i], "--h=", 4) == 0) winH = std::max(240, std::atoi(argv[i] + 4));
    }
    if (sessionGuidStr.empty()) {
        if (const char* s = std::getenv("RIFT_SESSION_GUID")) sessionGuidStr = s;
    }

    RiftNet::Logging::Logger::Init();
    TimerResolutionScope _hires(1);

    // SDL init
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS | SDL_INIT_TIMER) != 0) {
        spdlog::critical("SDL_Init failed: {}", SDL_GetError());
        return 12;
    }

    SDL_Window* win = SDL_CreateWindow(
        "RiftForgedAlphaClient_DX11",
        SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
        winW, winH,
        SDL_WINDOW_SHOWN | SDL_WINDOW_ALLOW_HIGHDPI | SDL_WINDOW_RESIZABLE
    );

    if (!win) {
        spdlog::critical("SDL_CreateWindow failed: {}", SDL_GetError());
        SDL_Quit();
        return 12;
    }
    if (useRelativeMouse) SDL_SetRelativeMouseMode(SDL_TRUE);

    // Get HWND
    SDL_SysWMinfo wmi{};
    SDL_VERSION(&wmi.version);
    if (!SDL_GetWindowWMInfo(win, &wmi)) {
        spdlog::critical("SDL_GetWindowWMInfo failed: {}", SDL_GetError());
        SDL_DestroyWindow(win);
        SDL_Quit();
        return 13;
    }
    HWND hwnd = wmi.info.win.window;

    // Determine drawable size (pixel size).
    int drawableW = 0, drawableH = 0;
    SDL_GL_GetDrawableSize(win, &drawableW, &drawableH);
    if (drawableW <= 0 || drawableH <= 0) SDL_GetWindowSize(win, &drawableW, &drawableH);

    // Try skinned renderer first. If it succeeds, we DO NOT create a second DX swapchain.
    if (!InitSkinnedRenderer(gSkin, win, drawableW, drawableH)) {
        spdlog::error("[client] failed to init skinned renderer (will use local DX path for terrain/sky/ui2d)");
    }

    RenderHost rh{};
    if (gSkin.ready) {
        rh.init_rr(gSkin, drawableW, drawableH);
    }
    else {
        if (!rh.init_local(hwnd, drawableW, drawableH)) {
            spdlog::critical("DX11 init failed.");
            SDL_DestroyWindow(win);
            SDL_Quit();
            return 14;
        }
    }

    // Init extras on whichever device is active (if supported).
    if (rh.extrasOK) {
        ui2d::Init(rh.dev);
        simpledx::Init(rh.dev);
    }

    // Terrain load (optional)
    TerrainCfg tcfg = readTerrainCfgFromEnv(argc, argv);
    if (rh.extrasOK) {
        auto keys = scanTiles(tcfg);
        for (const auto& k : keys) {
            fs::path base = fs::path(tcfg.root) / fmtPattern(tcfg.pattern, k.x, k.y);
            std::optional<FloatTile> ft;
            { std::ifstream f(base, std::ios::binary); if (f.good()) ft = loadRAW32(tcfg, k, base); }
            if (!ft) {
                for (auto ext : { ".raw",".r32",".bin" }) {
                    fs::path p = base; p += ext;
                    std::ifstream f(p, std::ios::binary);
                    if (f.good()) { ft = loadRAW32(tcfg, k, p); if (ft) break; }
                }
            }
            if (ft) { g_tiles.push_back(*ft); break; } // first tile only (fast)
        }

        if (!g_tiles.empty()) {
            simpledx::BuildTerrainVBIB(g_tiles.front(), rh.dev, tcfg.stride);
        }
        else {
            spdlog::warn("[terrain] no tiles loaded (root='{}')", tcfg.root);
        }
    }

    // Net boot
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

    ClientRuntime rt{};
    RawHookCtx rawHook{ &rt };
    net.SetRawHook(&OnRawPacket, &rawHook);

    if (!net.Connect(ncfg)) {
        spdlog::critical("Net connect failed to {}:{}", host, (unsigned)port);
        SDL_DestroyWindow(win);
        SDL_Quit();
        return 11;
    }
    spdlog::info("Connected to {}:{}", host, (unsigned)port);

    bool running = true;
    float aimYaw = 0.0f;

    // Camera controls (orbit-ish).
    float camYaw = 0.0f;
    float camPitch = -0.35f;
    float camRadius = 15.0f;
    float camHeight = 7.0f;

    auto lastFrame = std::chrono::steady_clock::now();

    while (running) {
        auto frameNow = std::chrono::steady_clock::now();
        const float dtSec = (float)std::chrono::duration<double>(frameNow - lastFrame).count();
        lastFrame = frameNow;

        // --- Events ---
        SDL_Event e{};
        while (SDL_PollEvent(&e)) {
            switch (e.type) {
            case SDL_QUIT:
                running = false;
                break;

            case SDL_WINDOWEVENT:
                if (e.window.event == SDL_WINDOWEVENT_SIZE_CHANGED) {
                    // Prefer drawable size for HiDPI correctness.
                    int wpx = 0, hpx = 0;
                    SDL_GL_GetDrawableSize(win, &wpx, &hpx);
                    if (wpx <= 0 || hpx <= 0) { wpx = e.window.data1; hpx = e.window.data2; }
                    rh.resize(wpx, hpx);
                }
                break;

            case SDL_MOUSEMOTION:
                // Accumulate Yaw (Horizontal)
                aimYaw += (float)e.motion.xrel * 0.005f;
                // Keep yaw in [0, 2PI] range for determinism
                if (aimYaw > 6.28318f) aimYaw -= 6.28318f;
                if (aimYaw < 0.0f) aimYaw += 6.28318f;

                camYaw = aimYaw;

                // Accumulate Pitch (Vertical)
                camPitch += (float)e.motion.yrel * 0.005f;
                // Clamp pitch to avoid flipping the camera at the poles
                if (camPitch > 1.5f) camPitch = 1.5f;   // ~85 degrees
                if (camPitch < -1.5f) camPitch = -1.5f;
                break;

            case SDL_MOUSEBUTTONDOWN:
                if (e.button.button == SDL_BUTTON_LEFT) SendBasicAttack(net, rt);
                break;

            case SDL_KEYDOWN:
                if (e.key.keysym.sym == SDLK_ESCAPE) running = false;
                if (e.key.keysym.sym == SDLK_F1) vsync = !vsync;
                if (e.key.keysym.sym == SDLK_EQUALS || e.key.keysym.sym == SDLK_PLUS) camRadius = std::max(10.0f, camRadius - 3.0f);
                if (e.key.keysym.sym == SDLK_MINUS) camRadius = std::min(400.0f, camRadius + 3.0f);
                if (e.key.keysym.sym == SDLK_SPACE) SendRiftStepIntent(net, rt);
                if (e.key.keysym.sym == SDLK_t) drawTerrain = !drawTerrain;  // TOGGLE TERRAIN
                break;
            default:
                break;
            }
        }

        // --- Net pump (exactly once per frame) ---
        net.DispatchInbox();

        // Periodic state log
        static uint64_t lastMyCheckMs = 0;
        const uint64_t nowMs = NowMs();
        if (nowMs - lastMyCheckMs > 1000) {
            lastMyCheckMs = nowMs;
            const uint32_t me = (uint32_t)rt.my_id.load(std::memory_order_acquire);
            const bool hasMe = (me != 0) && (rt.ents.find(me) != rt.ents.end());
            spdlog::info("[client] my_id={} ents={} hasMe={}", me, rt.ents.size(), hasMe ? 1 : 0);
        }

        // --- Input (WASD) ---
        const Uint8* keys = SDL_GetKeyboardState(nullptr);
        const bool wKey = keys[SDL_SCANCODE_W] != 0;
        const bool aKey = keys[SDL_SCANCODE_A] != 0;
        const bool sKey = keys[SDL_SCANCODE_S] != 0;
        const bool dKey = keys[SDL_SCANCODE_D] != 0;
        const bool sprint = keys[SDL_SCANCODE_LSHIFT] != 0;

        float forward = float((wKey ? 1 : 0) - (sKey ? 1 : 0));
        float strafe = float((dKey ? 1 : 0) - (aKey ? 1 : 0));

        float aimX = 0.0f, aimZ = 1.0f;
        ComputeAimXZFromYaw(aimYaw, aimX, aimZ);

        if (forward != 0.0f || strafe != 0.0f) {
            SendMovementRawWithFlags(net, rt, strafe, forward, aimX, aimZ, sprint);
        }

        // ----- Build camera (Y-up, orbit around my entity if present) -----
        RMath::RVec3 target{ 0.0f, 0.0f, 0.0f };
        const uint32_t myId = (uint32_t)rt.my_id.load(std::memory_order_acquire);
        if (myId != 0) {
            auto it = rt.ents.find(myId);
            if (it == rt.ents.end() && !rt.ents.empty()) {
                it = rt.ents.begin();
                spdlog::warn("my_id {} not found, defaulting to ent {}", myId, it->first);
            }
            if (it != rt.ents.end()) {
                target = RMath::RVec3{ it->second.px, it->second.py, it->second.pz };
            }
        }

        const float fwdx = std::sinf(camYaw);
        const float fwdz = std::cosf(camYaw);

        float camX = target.x - fwdx * camRadius;
        float camZ = target.z - fwdz * camRadius;
        // Vertical offset: use target.y (the server's py)
        float camY = target.y + camHeight + std::sinf(camPitch) * camRadius * 0.35f;

        float view[16], proj[16];
        LookAtLH_CM(view, camX, camY, camZ, target.x, target.y, target.z, 0.0f, 1.0f, 0.0f);

        const float aspect = float(std::max(1, rh.w)) / float(std::max(1, rh.h));
        PerspectiveFovLH_CM(proj, 60.0f * 0.017453292519943295769f, aspect, 0.1f, 100.0f);

        // Sky wants view without translation
        float viewNoTrans[16];
        std::memcpy(viewNoTrans, view, sizeof(viewNoTrans));
        viewNoTrans[12] = 0.0f; viewNoTrans[13] = 0.0f; viewNoTrans[14] = 0.0f;

        // ----- Render (single beginFrame/endFrame; no duplicate clears/presents) -----
        const float clear[4] = { 0.05f, 0.06f, 0.08f, 1.0f };
        rh.beginFrame(clear);

        // In render section
        if (rh.extrasOK) {
            simpledx::DrawSky(rh.ctx, viewNoTrans, proj);

            if (drawTerrain) {
                simpledx::DrawTerrain(rh.ctx, view, proj);
            }

            ui2d::SetContext(rh.ctx, rh.w, rh.h);
        }
        if (gSkin.ready) {
            // VP matrix
            std::array<float, 16> vp_cm{};
            MatMulCM(vp_cm.data(), proj, view);
            gSkin.rr.setViewProjCM(vp_cm);

            // Advance animation
            gSkin.rr.tickAnimation(dtSec);

            // ---- Force pipeline state ----
            float blendFactor[4] = { 0,0,0,0 };
            rh.ctx->OMSetBlendState(nullptr, blendFactor, 0xffffffff);
            rh.ctx->OMSetDepthStencilState(nullptr, 0);
            rh.ctx->RSSetState(nullptr);

            // Re-assert viewport
            D3D11_VIEWPORT vp{};
            vp.Width = float(rh.w);
            vp.Height = float(rh.h);
            vp.MinDepth = 0.0f;
            vp.MaxDepth = 1.0f;
            vp.TopLeftX = 0;
            vp.TopLeftY = 0;
            rh.ctx->RSSetViewports(1, &vp);
            ID3D11RenderTargetView* rtv = nullptr;
            ID3D11DepthStencilView* dsv = nullptr;

            rr::DxHandles dxh{};
            if (gSkin.rr.getDxHandles(dxh)) {
                rtv = dxh.rtv;
                dsv = dxh.dsv;
            }

            rh.ctx->OMSetRenderTargets(1, &rtv, dsv);
            gSkin.rr.PrepareForSkinnedDraw();

            // ---- Create world matrix using std::array ----
            constexpr float kModelScale = 10.0f;       // large enough
            constexpr float kYawOffset = 0.0f;
            const uint32_t myId2 = (uint32_t)rt.my_id.load(std::memory_order_acquire);
            auto itMe = rt.ents.find(myId2);
            const MiniT& me = itMe->second;

            // Returns std::array<float,16>
            constexpr float kModelYOffset = 0.0f;
            const float relX = me.px - camX;
            const float relY = me.py - camY;
            const float relZ = me.pz - camZ;
            float px = 0, py = 0, pz = 0, pyaw = 0;

            if (itMe != rt.ents.end()) {
                px = itMe->second.px;
                py = itMe->second.py;
                pz = itMe->second.pz;
                pyaw = itMe->second.yaw;
                // spdlog::info("Model at x={} y={} z={}", px, py, pz);
            }
            else {
                // Fallback: Draw at origin so we know the renderer is working
                py = 0.0f;
                spdlog::info("Drawing at origin");
            }
            std::array<float, 16> worldCM = MakeWorldCM_YUpLH(
                me.px,
                me.py + kModelYOffset,
                me.pz,
                me.yaw,
                kModelScale,
                kYawOffset
            );

            spdlog::info("Model at x={} y={} z={}", me.px, me.py, me.pz);

            // ---- Draw ----
            gSkin.rr.drawSkinnedAtWorld(worldCM, gSkin.mat, gSkin.tex, false);
        }

        else if (rh.extrasOK) {
            // Fallback debug: project entities and draw dots
            if (!rt.ents.empty()) {
                const uint32_t me = (uint32_t)rt.my_id.load(std::memory_order_acquire);
                for (const auto& kv : rt.ents) {
                    const uint32_t id = kv.first;
                    const MiniT& t = kv.second;

                    float sx = 0.0f, sy = 0.0f;
                    if (!WorldToScreen(RMath::RVec3{ t.px, t.py, t.pz }, view, proj, (float)rh.w, (float)rh.h, sx, sy))
                        continue;

                    const bool isMe = (id == me);
                    const float size = isMe ? 10.0f : 6.0f;
                    const uint32_t col = isMe ? RGBA(255, 80, 80, 240) : RGBA(240, 220, 120, 220);
                    DrawRect2D(sx - size * 0.5f, sy - size * 0.5f, size, size, col);
                }
            }
        }

        if (rh.extrasOK) {
            // FORCE RESET before UI
            rh.ctx->VSSetShader(nullptr, nullptr, 0);
            rh.ctx->PSSetShader(nullptr, nullptr, 0);
            ID3D11Buffer* nullCB = nullptr;
            rh.ctx->VSSetConstantBuffers(0, 1, &nullCB);
            DrawHUD_MyBars(rt.ents, myId, (uint16_t)rh.w, (uint16_t)rh.h);

            // Mini connection/status strip (rect only, no text)
            const uint32_t bg = RGBA(0, 0, 0, 140);
            DrawRect2D(10.0f, 10.0f, 180.0f, 22.0f, bg);
        }

        rh.endFrame(vsync);

        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }


    net.Disconnect();

    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}
