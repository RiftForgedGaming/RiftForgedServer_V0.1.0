// RiftSyncServer.cpp — RF::RiftState + RWire + RFPhys + Abilities + TerrainService RAW32 tiling
// Build: VS2022 (/std:c++20). Single TU, no PCH.

#define NOMINMAX
#define _CRT_SECURE_NO_WARNINGS

// ===================== toggles =====================
#define DEV_SINGLE_CLIENT_FALLBACK 1
#define LOG_UNKNOWN_RAW_ONCE       1
#define DISABLE_SELF_CHECK         1
#define RF_FAST_INPUT_DECODE       1
#define RF_INPUT_DEBUG             1

// === C++ std ===
#include <cstdio>
#include <atomic>
#include <cassert>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <iostream>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_set>
#include <unordered_map>
#include <vector>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <regex>

// === TerrainService (your implementation) ===
#include "src/terrain/TerrainService/TerrainService.hpp"

// 1) Messages
#include "src/core/c2s_messages/c2s_messages.hpp"
#include "src/core/s2c_messages/s2c_messages.hpp"
#include "src/core/common_types/common_types.hpp"

// 2) Endian primitives
#include "src/core/serialization/rfh_wire_endian_and_serializers.hpp"

// 3) Wire core (Header/Kind + kVersion + PackHeader + template Unpack)
#include "src/core/serialization/rfh_wire_core.hpp"

// 4) C2S body-unpack shims so Dispatch can ADL-find them
#include "src/core/serialization/server_c2s_unpack_shims.hpp"

// 5) Your body packers (member/free Pack for each message)
#include "include/RiftHandler/rfh_serializer.hpp"

// 6) Our S2C header+body pack shim
#include "src/core/serialization/server_s2c_pack_shims.hpp"

// 6.5) Canonical forwarder: RiftHandler::Pack(out,msg) -> Wire::Pack(out,msg)
#include "src/core/serialization/rfh_pack_bridge.hpp"

// 7) Finally, the dispatcher
#include "include/net/Wire_Dispatch_Server.hpp"

// === Rift core ===
#include "RiftTime.hpp"
#include "include/RiftState/RiftState.hpp"         // RF::RiftState API
#include "include/RiftHandler/rfh_public.hpp"      // EntityView + encode_s2c_snapshot

// === Optional self-check ===
#include "src/core/Server/RiftSelfCheck/RiftSelfCheck.hpp"
#if DISABLE_SELF_CHECK
#  undef  RFS_HAS_SELF_CHECK
#  define RFS_HAS_SELF_CHECK 0
#else
#  if __has_include("RiftSelfCheck.hpp")
#    include "RiftSelfCheck.hpp"
#    define RFS_HAS_SELF_CHECK 1
#  else
#    define RFS_HAS_SELF_CHECK 0
#  endif
#endif

// === Transport (RiftNet C-API) ===
#include "RiftServer.hpp"
#include "RiftCommon.hpp"

// === Timer resolution helper (Windows) ===
#include "../../utilities/TimerResolution/TimerResolution.hpp"

// === Logger ===
#include "../../utilities/logger/Logger.hpp"

// === Physics ===
#include "RiftPhys/RiftPhysAPI.hpp"
#include <btBulletDynamicsCommon.h>

// === Abilities ===
#include "include/RiftAbilities/RiftAbilities.hpp"
#include "include/RiftAbilities/AbilityIDs.hpp"

// Short aliases
namespace RH = ::RiftHandler;
namespace C2S = ::RiftHandler::C2S;
namespace S2C = ::RiftHandler::S2C;
namespace Shared = ::RiftHandler::Shared;
namespace RWire = ::RiftHandler::Wire;

// ===================== Config =====================
namespace RFK {
    static constexpr uint32_t DT_US = 5000;       // 200 Hz
    static constexpr uint32_t ENTS = 50;
    static constexpr uint32_t LOG_WINDOW_TICKS = 200;

    static constexpr size_t   SNAP_RESERVE_BYTES = 8192;

    static constexpr float    TOPDOWN_PLANE_Y = 0.f; // Z-up
    static constexpr float    INPUT_SPEED = 4.0f;
    static constexpr uint16_t LISTEN_PORT = 8888;

    static constexpr bool     DEMO_AUTOPILOT = false;
}

// ===================== Perf/Budget =====================
namespace Perf {
    using steady = std::chrono::steady_clock;
    static inline steady::time_point now() { return steady::now(); }
    static inline uint64_t ns(steady::duration d) { return std::chrono::duration_cast<std::chrono::nanoseconds>(d).count(); }
    struct ScopeTimer { steady::time_point t0{ now() }; uint64_t elapsed_ns() const { return ns(steady::now() - t0); } };
    struct BudgetMeter {
        const char* name; uint64_t ns_budget; int tripN; int overN{ 0 }; bool tripped{ false };
        uint64_t acc_ns{ 0 }; std::vector<uint32_t> samples_ns;
        void begin_window(size_t expect) { samples_ns.clear(); samples_ns.reserve(expect); acc_ns = 0; overN = 0; tripped = false; }
        void sample(uint64_t ns) { acc_ns += ns; samples_ns.push_back((uint32_t)std::min<uint64_t>(ns, UINT32_MAX)); if (ns > ns_budget) { if (++overN >= tripN) { tripped = true; overN = 0; } } }
        double avg_ms() const { const size_t n = samples_ns.size(); return n ? (double(acc_ns) / 1e6) / double(n) : 0.0; }
        double pct_ms(double p) const {
            if (samples_ns.empty()) return 0.0; std::vector<uint32_t> tmp = samples_ns;
            const size_t k = (size_t)std::clamp(std::ceil(p * (tmp.size() - 1)), 0.0, double(tmp.size() - 1));
            std::nth_element(tmp.begin(), tmp.begin() + k, tmp.end()); return double(tmp[k]) / 1e6;
        }
    };
    struct Budgets {
        BudgetMeter pump{ "pump",      300'000, 8 };
        BudgetMeter dispatch{ "dispatch",600'000,8 };
        BudgetMeter phys{ "phys",    1'200'000,8 };
        BudgetMeter snap{ "snapshot",  700'000,8 };
        BudgetMeter send{ "send",      400'000,8 };
        bool degrade_compression{ false }, degrade_interest{ false };
        void begin_window(size_t expect) { pump.begin_window(expect); dispatch.begin_window(expect); phys.begin_window(expect); snap.begin_window(expect); send.begin_window(expect); degrade_compression = degrade_interest = false; }
        void end_window_apply() { degrade_compression = degrade_compression || snap.tripped || send.tripped; degrade_interest = degrade_interest || phys.tripped || dispatch.tripped; }
    };
}

// =============== RF::EntityID helpers =================
static inline uint32_t eid_u32(RF::EntityID id) noexcept { return id.v; }
static inline RF::EntityID eid_from_u32(uint32_t v) noexcept { RF::EntityID id{}; id.v = v; return id; }

// ============== Snapshot frame (RWire header + RFH payload) ==============
struct SnapshotStatsLite { uint32_t frame_bytes{ 0 }; };

static bool build_full_snapshot_frame(RF::RiftState& s,
    uint64_t /*tick*/, uint64_t /*last_tick_unused*/,
    std::vector<uint8_t>& out_frame,
    SnapshotStatsLite* stats)
{
    using RiftHandler::EntityView;

    std::vector<EntityView> views; views.reserve(256);
    s.for_each_entity([&](RF::EntityID id) {
        RF::Transform t{}; if (!s.get_transform(id, t)) return;

        uint8_t hp8 = 0, will8 = 0;
        if (RF::StatsComponent sc{}; s.get_stats(id, sc)) {
            const int hp = std::clamp(sc.health, 0, 255);
            const int will = std::clamp(sc.will, 0, 255);
            hp8 = static_cast<uint8_t>(hp);
            will8 = static_cast<uint8_t>(will);
        }

        EntityView v{};
        v.id = eid_u32(id);
        v.px = t.px; v.py = t.py; v.pz = t.pz; v.yaw = t.yaw;
        v.anim_state = (uint16_t(hp8) << 8) | uint16_t(will8);

        views.push_back(v);
        });
    std::sort(views.begin(), views.end(), [](const EntityView& a, const EntityView& b) { return a.id < b.id; });

    RiftHandler::S2C_Snapshot_Header hdr{ 0u, 0u, (uint16_t)views.size() };
    std::vector<uint8_t> payload(18u + (uint32_t)views.size() * 22u);
    uint32_t pay_len = 0;
    auto st = RiftHandler::encode_s2c_snapshot(hdr, views.data(), (uint16_t)views.size(),
        payload.data(), (uint32_t)payload.size(), &pay_len);
    if (st != RiftHandler::Status::OK) return false;

    out_frame.clear(); out_frame.reserve(8 + pay_len);
    RWire::Header hh{
        static_cast<uint16_t>(RWire::Kind::S2C_Snapshot),
        RWire::kVersion,
        static_cast<uint32_t>(pay_len)
    };
    RWire::PackHeader(out_frame, hh);
    out_frame.insert(out_frame.end(), payload.data(), payload.data() + pay_len);

    if (stats) stats->frame_bytes = (uint32_t)out_frame.size();
    return true;
}

static inline S2C::QPos3 MetersToQPos3(float x, float y, float z) {
    auto q = [](float m) -> int32_t { return (int32_t)std::llround(m * 100.0f); };
    return S2C::QPos3{ q(x), q(y), q(z) };
}

// ===================== RiftNet transport (stable ConnId) =====================
class RiftNetTransport {
public:
    using ConnId = uint32_t;
    RiftNetTransport() = default;
    ~RiftNetTransport() { if (server_) { rift_server_stop(server_); rift_server_destroy(server_); } }

    bool init(uint16_t listen_port) {
        const char* bind_addrs[] = { "0.0.0.0" };
        for (const char* addr : bind_addrs) {
            uint16_t port = listen_port;
            for (int attempt = 0; attempt < 16; ++attempt) {
                RiftServerConfig cfg{}; cfg.host_address = addr; cfg.port = port;
                cfg.event_callback = &RiftNetTransport::on_event_trampoline; cfg.user_data = this;
                server_ = rift_server_create(&cfg);
                if (!server_) { std::cerr << "RiftNet: rift_server_create failed for " << addr << ":" << port << "\n"; return false; }
                const RiftResult rr = rift_server_start(server_);
                if (rr == RIFT_SUCCESS) { std::cout << "RiftNet: listening on " << addr << ":" << port << "\n"; return true; }
                std::cerr << "RiftNet: start failed (code=" << (int)rr << ") on " << addr << ":" << port << ", retrying...\n";
                rift_server_destroy(server_); server_ = nullptr; ++port;
            }
        }
        std::cerr << "RiftNet: ERROR — unable to bind/start after retries.\n";
        return false;
    }

    struct Packet {
        ConnId        conn;
        bool          resolved;
        std::vector<uint8_t> bytes;
    };
    struct ConnEvent { enum Type { Connect, Disconnect } type; ConnId conn; };

    void drain_packets(std::vector<Packet>& out) { std::lock_guard<std::mutex> lk(inbox_mtx_); out.swap(inbox_); }
    void drain_conn_events(std::vector<ConnEvent>& o) { std::lock_guard<std::mutex> lk(conn_mtx_);  o.swap(conn_events_); }

    void send_snapshot(const std::vector<uint8_t>& frame) {
        if (!server_ || frame.empty()) return;
        rift_server_broadcast(server_, frame.data(), (uint32_t)frame.size());
        std::lock_guard<std::mutex> lock(conn_mtx_);
        frames_sent_ += conns_active_.size();
        bytes_sent_ += frame.size() * conns_active_.size();
    }

    void send_to(ConnId conn, const void* data, uint32_t size) {
        if (!server_ || !data || size == 0) return;
        RiftClientId raw{};
        {
            std::lock_guard<std::mutex> lk(map_mtx_);
            auto it = conn2raw_.find(conn);
            if (it == conn2raw_.end()) return;
            raw = it->second;
        }
        rift_server_send(server_, raw, static_cast<const uint8_t*>(data), size);
    }

    size_t frames_sent() const { return frames_sent_; }
    size_t bytes_sent()  const { return bytes_sent_; }

private:
    static void on_event_trampoline(const RiftEvent* ev, void* user) {
        auto* self = static_cast<RiftNetTransport*>(user); if (!self || !ev) return; self->on_event(ev);
    }

    ConnId stable_from_raw(RiftClientId raw, bool& resolved) {
        std::lock_guard<std::mutex> lk(map_mtx_);
        auto it = raw2conn_.find(raw);
        if (it != raw2conn_.end()) { resolved = true; return it->second; }
#if DEV_SINGLE_CLIENT_FALLBACK
        if (conns_active_.size() == 1) { resolved = false; return *conns_active_.begin(); }
#endif
        resolved = false; return 0;
    }

    void on_event(const RiftEvent* ev) {
        switch (ev->type) {
        case RIFT_EVENT_CLIENT_CONNECTED: {
            const RiftClientId raw = ev->data.client_id;
            ConnId cid;
            {
                std::lock_guard<std::mutex> lk(map_mtx_);
                cid = ++next_conn_id_;
                raw2conn_[raw] = cid;
                conn2raw_[cid] = raw;
            }
            {
                std::lock_guard<std::mutex> lk2(conn_mtx_);
                conns_active_.insert(cid);
                conn_events_.push_back(ConnEvent{ ConnEvent::Connect, cid });
            }
            std::cout << "[net] client+1 (conn=" << cid << ")\n";
            break;
        }
        case RIFT_EVENT_CLIENT_DISCONNECTED: {
            const RiftClientId raw = ev->data.client_id;
            ConnId cid = 0;
            {
                std::lock_guard<std::mutex> lk(map_mtx_);
                auto it = raw2conn_.find(raw);
                if (it != raw2conn_.end()) { cid = it->second; raw2conn_.erase(it); conn2raw_.erase(cid); }
            }
            {
                std::lock_guard<std::mutex> lk2(conn_mtx_);
                if (cid) conns_active_.erase(cid);
                conn_events_.push_back(ConnEvent{ ConnEvent::Disconnect, cid });
            }
            std::cout << "[net] client-1 (conn=" << cid << ")\n";
            break;
        }
        case RIFT_EVENT_PACKET_RECEIVED: {
            const RiftPacket& p = ev->data.packet;
            if (p.size == 0 || p.data == nullptr) return;

            bool resolved = false;
            ConnId cid = stable_from_raw(ev->data.packet.sender_id, resolved);
#if DEV_SINGLE_CLIENT_FALLBACK && LOG_UNKNOWN_RAW_ONCE
            if (!resolved && cid && !warned_fallback_) {
                warned_fallback_ = true;
                std::cout << "[warn] raw client handle unmapped; attributing packets to the only live connection (dev fallback).\n";
            }
#endif
            if (!cid) return;

            std::lock_guard<std::mutex> lk(inbox_mtx_);
            inbox_.push_back(Packet{ cid, resolved, std::vector<uint8_t>(p.data, p.data + p.size) });
            break;
        }
        default: break;
        }
    }

private:
    RiftServerHandle server_ = nullptr;

    // mapping raw handle <-> stable conn id
    std::mutex map_mtx_;
    std::unordered_map<RiftClientId, ConnId> raw2conn_;
    std::unordered_map<ConnId, RiftClientId> conn2raw_;
    ConnId next_conn_id_{ 0 };
    bool warned_fallback_{ false };

    // inbox / events
    std::mutex inbox_mtx_;   std::vector<Packet> inbox_;
    std::mutex conn_mtx_;    std::vector<ConnEvent> conn_events_;
    std::unordered_set<ConnId> conns_active_;

    std::atomic<size_t> frames_sent_{ 0 }, bytes_sent_{ 0 };
};

// ===================== Physics helpers =====================
static inline btRigidBody* FindBodyByEntity(RFPhys::World& world, uint32_t eid) {
    auto* w = world.raw(); if (!w) return nullptr;
    auto& arr = w->getCollisionObjectArray();
    for (int i = 0, n = arr.size(); i < n; ++i) {
        btCollisionObject* o = arr[i];
        if (!o) continue;
        if ((uint32_t)o->getUserIndex() == eid)
            if (btRigidBody* rb = btRigidBody::upcast(o)) return rb;
    }
    return nullptr;
}

struct IgnoreSelfRay : public btCollisionWorld::ClosestRayResultCallback {
    int ignoreUserIndex;
    IgnoreSelfRay(const btVector3& from, const btVector3& to, int ignore)
        : btCollisionWorld::ClosestRayResultCallback(from, to), ignoreUserIndex(ignore) {}
    btScalar addSingleResult(btCollisionWorld::LocalRayResult& rayResult, bool normalInWorldSpace) override {
        if (rayResult.m_collisionObject && rayResult.m_collisionObject->getUserIndex() == ignoreUserIndex)
            return 1.0f;
        return ClosestRayResultCallback::addSingleResult(rayResult, normalInWorldSpace);
    }
};

struct IgnoreSelfSweep : public btCollisionWorld::ClosestConvexResultCallback {
    int ignoreUserIndex;
    IgnoreSelfSweep(const btVector3& from, const btVector3& to, int ignore)
        : btCollisionWorld::ClosestConvexResultCallback(from, to), ignoreUserIndex(ignore) {
        m_collisionFilterMask = 0xFFFF;
    }
    bool needsCollision(btBroadphaseProxy* proxy0) const override {
        if (!ClosestConvexResultCallback::needsCollision(proxy0)) return false;
        const btCollisionObject* co = static_cast<const btCollisionObject*>(proxy0->m_clientObject);
        return !co || co->getUserIndex() != ignoreUserIndex;
    }
};

// === tiny 3-field header parser (LE) for fast-path ===
static inline uint16_t rf_le16(const uint8_t* p) { return (uint16_t)p[0] | (uint16_t(p[1]) << 8); }
static inline uint32_t rf_le32(const uint8_t* p) { return (uint32_t)p[0] | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24); }
static inline float    rf_lef32(const uint8_t* p) { uint32_t u = rf_le32(p); float f; std::memcpy(&f, &u, 4); return f; }
struct RF_ParsedHdr { bool ok = false; uint16_t kind = 0, ver = 0; uint32_t len = 0; const uint8_t* body = nullptr; };
static RF_ParsedHdr rf_parse_hdr_3field(const uint8_t* data, size_t n) {
    RF_ParsedHdr H; if (n < 8) return H;
    const uint16_t k = rf_le16(data + 0);
    const uint16_t v = rf_le16(data + 2);
    const uint32_t L = rf_le32(data + 4);
    if (8ull + (uint64_t)L > n) return H;
    H.ok = true; H.kind = k; H.ver = v; H.len = L; H.body = data + 8; return H;
}

// ===================== RAW32 directory scan helpers =====================
namespace TerrainScan {
    using Key = TerrainTileKey;

    static bool ParseXY(const std::string& stem, int& x, int& y) {
        // hm_x-2_y3 , x2_y-1
        {
            std::regex re(R"(.*?x(-?\d+)[\-_]?y(-?\d+).*)", std::regex::icase);
            std::smatch m; if (std::regex_match(stem, m, re)) { x = std::stoi(m[1]); y = std::stoi(m[2]); return true; }
        }
        // r<num>_c<num>
        {
            std::regex re(R"(.*?r(-?\d+)[\-_]?c(-?\d+).*)", std::regex::icase);
            std::smatch m; if (std::regex_match(stem, m, re)) { y = std::stoi(m[1]); x = std::stoi(m[2]); return true; }
        }
        // <row>_<col> (y_x)
        {
            std::regex re(R"(.*?(-?\d+)[\-_](-?\d+).*)", std::regex::icase);
            std::smatch m; if (std::regex_match(stem, m, re)) { y = std::stoi(m[1]); x = std::stoi(m[2]); return true; }
        }
        return false;
    }

    static std::vector<Key> FindTilesInDir(const std::filesystem::path& root) {
        std::vector<Key> out;
        if (!std::filesystem::exists(root)) return out;
        std::unordered_set<int64_t> seen;

        auto makeKey = [&](int x, int y) {
            Key k{ x, y };
            const int64_t kk = TerrainKey(k.x, k.y);
            if (seen.insert(kk).second) out.push_back(k);
            };

        for (auto& e : std::filesystem::directory_iterator(root)) {
            if (!e.is_regular_file()) continue;
            const auto p = e.path();
            // accept files with NO extension (preferred for RAW32), or .raw/.r32/.bin for convenience
            const bool accept = !p.has_extension() || p.extension() == ".raw" || p.extension() == ".r32" || p.extension() == ".bin";
            if (!accept) continue;

            int x = 0, y = 0;
            if (ParseXY(p.stem().string(), x, y)) {
                makeKey(x, y);
            }
        }
        std::sort(out.begin(), out.end(), [](const Key& a, const Key& b) {
            if (a.y != b.y) return a.y < b.y; return a.x < b.x;
            });
        return out;
    }
}

// ===================== Abilities bus adapter =====================
struct ServerAbilitiesBus : public RiftAbilities::IBus {
    struct Backref {
        std::unordered_map<uint32_t, std::vector<RF::EntityID>>* owned;
        RiftNetTransport* net;
    } ref;
    explicit ServerAbilitiesBus(Backref r) : ref(r) {}
    bool conn_to_player(uint32_t conn, RF::EntityID& out) override {
        auto& owned = *ref.owned;
        auto it = owned.find(conn);
        if (it == owned.end() || it->second.empty()) return false;
        out = it->second.front();
        return true;
    }
    void send_to(uint32_t conn, const std::vector<uint8_t>& bytes) override {
        ref.net->send_to(conn, bytes.data(), (uint32_t)bytes.size());
    }
};

// ===== Ability Will cost table =====
static int WillCostForAbility(uint32_t ability_id) {
    using namespace RiftAbilities;
    switch (ability_id) {
    case A_PLAYER_SOLAR_L1_SOLAR_BURST: return 20;
    default: return 10;
    }
}

// ============== Server =====================
class RiftSyncServer : public RiftServerDispatch::IHandlers {
public:
    RiftSyncServer() = default;

    uint64_t current_tick_{ 0 };

    bool init(uint32_t dt_us, uint64_t start_tick) {
        clock_.init(dt_us, start_tick);
        frame_.reserve(RFK::SNAP_RESERVE_BYTES);

        // ---- Physics world (Z-up)
        RFPhys::World::CreateDesc physDesc{};
        physDesc.gravity = { 0, 0, -9.81f };
        physDesc.enableMultithread = true;
        physDesc.solverPoolSize = 4;
        if (!phys_.init(physDesc)) {
            std::cerr << "[phys] init failed\n";
            return false;
        }

        // ---- TerrainService: load RAW32 grid and attach to Bullet
        if (!build_terrain_from_env()) {
            std::cerr << "[terrain] WARNING: no tiles loaded; using empty flat world.\n";
        }

        // ---- Abilities (bus wires to connection & net)
        abilities_bus_ = std::make_unique<ServerAbilitiesBus>(ServerAbilitiesBus::Backref{ &owned_, &net_ });
        abilities_ = std::make_unique<RiftAbilities::Module>(state_, phys_, *abilities_bus_);

        state_.set_on_despawn([this](RF::EntityID id) {
            phys_.removeBody(eid_u32(id));
            input_.erase(eid_u32(id));
            auto it = std::find_if(ids_.begin(), ids_.end(),
                [&](RF::EntityID e) { return eid_u32(e) == eid_u32(id); });
            if (it != ids_.end()) { *it = ids_.back(); ids_.pop_back(); }
            });

#if RFS_HAS_SELF_CHECK
        // no-op when disabled
#endif
        cnt_.window_start_tick = start_tick;
        cnt_.frames_sent_start = net_.frames_sent();
        budgets_.begin_window(RFK::LOG_WINDOW_TICKS);
        return true;
    }

    bool start_network(uint16_t port) { return net_.init(port); }

    void spawn_entities(uint32_t n) {
        for (uint32_t i = 0; i < n; ++i) {
            RF::MonsterCreateParams mp{};
            mp.archetype_id = RF::ArchetypeID{ 1 };
            mp.initial_transform = RF::Transform{ float(i) * 0.5f, RFK::TOPDOWN_PLANE_Y, 0.0f, 0.0f };
            mp.level = 1 + (i % 5);
            RF::EntityID id = state_.create_monster(mp);
            ids_.push_back(id);
            spawn_physics_for(id, mp.initial_transform);
        }
        std::cout << "Spawned " << n << " entities\n";
    }

    void tick_once() {
        using Perf::ScopeTimer;
        const uint64_t t = clock_.tick();
        current_tick_ = t;
        const float dt_s = float(clock_.dt_us()) / 1'000'000.0f;

        handle_conn_events();

        // Drain & dispatch
        {
            ScopeTimer TT;
            std::vector<RiftNetTransport::Packet> packets; net_.drain_packets(packets);
            for (auto& p : packets) {
                if (p.conn == 0) continue;
                current_conn_ = p.conn;
#if RF_FAST_INPUT_DECODE
                if (try_handle_inputs_fast(p.bytes, p.conn)) continue;
#endif
                (void)RiftServerDispatch::DispatchC2S(p.bytes.data(), (uint32_t)p.bytes.size(), *this);
            }
            budgets_.pump.sample(TT.elapsed_ns());
        }

        if constexpr (RFK::DEMO_AUTOPILOT) {
            if (!ids_.empty()) {
                const float ang = float(t % (RFK::LOG_WINDOW_TICKS * 10)) * 0.01f;
                auto eid = ids_[0];
                apply_input(eid, 0.75f * std::cos(ang), 0.75f * std::sin(ang), 0.0f);
            }
        }
        state_.flush_destruction_queue();

        // Apply inputs
        {
            for (auto& kv : input_) kv.second.inactive_s += dt_s;

            state_.for_each_entity([&](RF::EntityID e) {
                const uint32_t id = eid_u32(e);
                RF::Transform t{}; if (!state_.get_transform(e, t)) return;

                float strafe = 0.f, forward = 0.f, yawRate = 0.f;
                auto it = input_.find(id);
                if (it != input_.end() && it->second.inactive_s < 0.100f) {
                    strafe = it->second.strafe;
                    forward = it->second.forward;
                    yawRate = it->second.yawRate;
                }

                const float c = std::cos(t.yaw), s = std::sin(t.yaw);
                const float vx = (c * strafe - s * forward) * RFK::INPUT_SPEED;
                const float vy = (s * strafe + c * forward) * RFK::INPUT_SPEED;

                if (btRigidBody* rb = FindBodyByEntity(phys_, id)) {
                    const btScalar vz = rb->getLinearVelocity().getZ();
                    rb->setLinearVelocity(btVector3(vx, vy, vz));
                    if (std::fabs(vx) + std::fabs(vy) > 0.001f) rb->activate(true);
                }

                t.yaw += yawRate * 0.45f * dt_s;
                if (t.yaw > 3.14159265f) t.yaw -= 6.28318531f;
                if (t.yaw < -3.14159265f) t.yaw += 6.28318531f;
                state_.set_transform(e, t);
                });
        }

        // Step physics
        { ScopeTimer TT; phys_.step(dt_s, 1, dt_s); budgets_.phys.sample(TT.elapsed_ns()); }

        // Pull poses back
        state_.for_each_entity([&](RF::EntityID e) {
            const uint32_t id = eid_u32(e);
            btRigidBody* rb = FindBodyByEntity(phys_, id);
            if (!rb) return;
            const btTransform& bt = rb->getWorldTransform();
            const btVector3 o = bt.getOrigin();
            RF::Transform t{};
            if (!state_.get_transform(e, t)) return;
            t.px = (float)o.x();
            t.py = (float)o.y();
            t.pz = (float)o.z();
            state_.set_transform(e, t);
            });

        // Build + send snapshot
        SnapshotStatsLite stats{};
        { ScopeTimer TT; (void)build_full_snapshot_frame(state_, t, last_snapshot_tick_, frame_, &stats); budgets_.snap.sample(TT.elapsed_ns()); }
        cnt_.snapshot_bytes += stats.frame_bytes;
        { ScopeTimer TT; net_.send_snapshot(frame_); budgets_.send.sample(TT.elapsed_ns()); }
        last_snapshot_tick_ = t;

#if RFS_HAS_SELF_CHECK
        if (!ids_.empty()) {/* hooks */ }
#endif

        if ((t > 0) && (t % RFK::LOG_WINDOW_TICKS) == 0ull) {
            budgets_.end_window_apply();
            print_window_stats(t, stats);
            reset_window_counters(t);
            budgets_.begin_window(RFK::LOG_WINDOW_TICKS);
        }
        clock_.step();
    }

    void shutdown() {
        // remove terrain bodies
        auto* w = phys_.raw();
        for (auto& b : terrain_bodies_) TerrainService::RemoveFromBulletWorld(w, b);
        terrain_bodies_.clear();
        phys_.shutdown();
    }

private: // ====== C2S Handlers ======
    void On(const C2S::MovementInputMsg& m) override {
        const float strafe = m.local_direction_intent.x;
        const float forward = m.local_direction_intent.y;

        auto it = owned_.find(current_conn_);
        if (it == owned_.end() || it->second.empty()) {
            std::cout << "  (warn: client has no owned entities) conn=" << current_conn_ << "\n";
            return;
        }
        const RF::EntityID eid = it->second.front();
        apply_input(eid, strafe, forward, 0.0f);

        if (abilities_) {
            Shared::Vec3 dir = m.aim_direction;
            if (std::fabs(dir.x) + std::fabs(dir.y) + std::fabs(dir.z) < 1e-6f)
                dir = m.local_direction_intent;
            abilities_->on_rift_dir_intent(current_conn_, dir);
        }
    }

    void On(const C2S::TurnIntentMsg& m) override {
        const float delta_deg = m.turn_delta_degrees;
        const float dt_s = float(clock_.dt_us()) / 1'000'000.0f;
        const float yawRate = (delta_deg * 3.14159265f / 180.0f) / std::max(dt_s, 1e-6f);

        auto it = owned_.find(current_conn_);
        if (it == owned_.end() || it->second.empty()) return;

        const RF::EntityID eid = it->second.front();
        apply_input(eid, 0.0f, 0.0f, yawRate);
    }

    void On(const C2S::RiftStepActivationMsg& m) override {
        auto it = owned_.find(current_conn_);
        if (it == owned_.end() || it->second.empty()) return;
        const RF::EntityID eid = it->second.front();

        if (!riftstep_ready(eid)) {
            const uint64_t remain_ticks = riftstep_cd_until_[eid_u32(eid)] - current_tick_;
            const double remain_ms = double(remain_ticks) * double(clock_.dt_us()) / 1000.0;
            std::cout << "[rift] DENY (cooldown) eid=" << eid_u32(eid)
                << " remain_ms=" << remain_ms << "\n";
            return;
        }
        do_riftstep_physics_and_emit(current_conn_, eid, m);
        arm_riftstep_cd(eid, 1.25);
    }

    void On(const C2S::BasicAttackIntentMsg& m) override {
        auto it = owned_.find(current_conn_);
        if (it == owned_.end() || it->second.empty()) return;
        const RF::EntityID eid = it->second.front();
        (void)m;
        test_melee_capsule_sweep(eid, 2.5f);
    }

    void On(const C2S::UseAbilityMsg& m) override {
        auto it = owned_.find(current_conn_);
        if (it == owned_.end() || it->second.empty()) return;
        const RF::EntityID eid = it->second.front();

        RF::StatsComponent stats{};
        const int willCost = WillCostForAbility(m.ability_id);
        if (state_.get_stats(eid, stats)) {
            if (stats.will < willCost) {
                std::cout << "[ability] DENY (no will) eid=" << eid_u32(eid)
                    << " have=" << stats.will << " need=" << willCost << "\n";
                return;
            }
        }
#ifdef RF_STATE_HAS_SPEND_WILL
        if (!state_.spend_will(eid, willCost)) return;
#endif
        Shared::Vec3 tgt = m.target_position;
        bool hasTgt = (std::fabs(tgt.x) + std::fabs(tgt.y) + std::fabs(tgt.z)) > 1e-5f;
        test_projectile_raycast(eid, hasTgt ? &tgt : nullptr, 12.0f);
    }

    void On(const C2S::InteractMsg& /*m*/) override {}

    void On(const C2S::PingMsg& m) override {
        S2C::S2C_Pong pong{
            static_cast<uint32_t>(current_tick_),
            static_cast<uint32_t>(m.client_timestamp_ms & 0xFFFFFFFFu)
        };
        std::vector<uint8_t> bytes; RiftHandler::Pack(bytes, pong);
        net_.send_to(current_conn_, bytes.data(), (uint32_t)bytes.size());
    }

    void On(const C2S::JoinRequestMsg& m) override {
        auto& vec = owned_[current_conn_];
        if (vec.empty()) { (void)spawn_player_for(current_conn_); }
        const auto first = it_or_first_owned(current_conn_);
        const uint32_t player_id = eid_u32(first);

        S2C::S2C_JoinSuccess ok{
            static_cast<uint64_t>(player_id),
            static_cast<uint16_t>(1'000'000 / RFK::DT_US),
            RWire::kVersion,
            0u
        };
        std::vector<uint8_t> bytes; RiftHandler::Pack(bytes, ok);
        net_.send_to(current_conn_, bytes.data(), (uint32_t)bytes.size());
        std::cout << "[join] conn=" << current_conn_ << " -> eid=" << player_id << "\n";
    }

    // RiftStep cooldown
    std::unordered_map<uint32_t, uint64_t> riftstep_cd_until_;
    static uint64_t ticks_from_us(uint64_t us, uint32_t dt_us) { return (us + dt_us - 1) / dt_us; }
    bool riftstep_ready(RF::EntityID eid) const {
        const uint32_t id = eid_u32(eid);
        auto it = riftstep_cd_until_.find(id);
        return it == riftstep_cd_until_.end() || current_tick_ >= it->second;
    }
    void arm_riftstep_cd(RF::EntityID eid, double seconds) {
        const uint64_t cd_us = (uint64_t)std::llround(seconds * 1'000'000.0);
        const uint64_t cd_ticks = ticks_from_us(cd_us, clock_.dt_us());
        riftstep_cd_until_[eid_u32(eid)] = current_tick_ + cd_ticks;
    }

private: // ====== helpers ======
    struct InputState { float strafe{ 0 }, forward{ 0 }, yawRate{ 0 }; float inactive_s{ 999.f }; };

    void apply_input(RF::EntityID eid, float strafe, float forward, float yawRate) {
        const uint32_t key = eid_u32(eid);
        auto& st = input_[key];
        st.strafe = std::clamp(strafe, -1.f, 1.f);
        st.forward = std::clamp(forward, -1.f, 1.f);
        st.yawRate = yawRate;
        st.inactive_s = 0.0f;
    }

#if RF_FAST_INPUT_DECODE
    bool try_handle_inputs_fast(const std::vector<uint8_t>& bytes, RiftNetTransport::ConnId conn) {
        using K = RWire::Kind;
        if (bytes.size() < 8) return false;
        const auto H = rf_parse_hdr_3field(bytes.data(), bytes.size());
        if (!H.ok || H.ver != RWire::kVersion) return false;

        if (H.kind != (uint16_t)K::C2S_MovementInput && H.kind != (uint16_t)K::C2S_TurnIntent)
            return false;

        auto it = owned_.find(conn);
        if (it == owned_.end() || it->second.empty()) return true; // handled (no owner)
        const RF::EntityID eid = it->second.front();

        static uint64_t lastLogNs = 0;

        if (H.kind == (uint16_t)K::C2S_MovementInput) {
            if (H.len < (8 + 4 + 12 + 12 + 4)) return true;
            const float local_x = rf_lef32(H.body + 8 + 4 + 0);
            const float local_y = rf_lef32(H.body + 8 + 4 + 4);
            apply_input(eid, local_x, local_y, 0.0f);

            if (abilities_) abilities_->on_rift_dir_intent(conn, Shared::Vec3{ local_x, local_y, 0.0f });

#if RF_INPUT_DEBUG
            uint64_t now = Perf::ns(Perf::steady::now() - Perf::steady::time_point{});
            if (now - lastLogNs > 250000000ull) {
                lastLogNs = now;
                if (std::fabs(local_x) + std::fabs(local_y) > 0.01f)
                    std::cout << "[inp] move conn=" << conn << " eid=" << eid_u32(eid)
                    << " s=" << local_x << " f=" << local_y << "\n";
            }
#endif
            if (btRigidBody* rb = FindBodyByEntity(phys_, eid_u32(eid))) rb->activate(true);
            return true;
        }

        if (H.kind == (uint16_t)K::C2S_TurnIntent) {
            if (H.len < 12) return true;
            const float delta_deg = rf_lef32(H.body + 8);
            const float dt_s = float(clock_.dt_us()) / 1'000'000.0f;
            const float yawRate = (delta_deg * 3.14159265f / 180.0f) / std::max(dt_s, 1e-6f);
            apply_input(eid, 0.0f, 0.0f, yawRate);
#if RF_INPUT_DEBUG
            uint64_t now = Perf::ns(Perf::steady::now() - Perf::steady::time_point{});
            if (now - lastLogNs > 250000000ull) {
                lastLogNs = now;
                if (std::fabs(delta_deg) > 0.001f)
                    std::cout << "[inp] turn conn=" << conn << " eid=" << eid_u32(eid)
                    << " ddeg=" << delta_deg << "\n";
            }
#endif
            return true;
        }
        return false;
    }
#endif

    RF::EntityID it_or_first_owned(RiftNetTransport::ConnId conn) const {
        auto it = owned_.find(conn);
        if (it == owned_.end() || it->second.empty()) return RF::EntityID{};
        return it->second[0];
    }

    void spawn_physics_for(RF::EntityID eid, const RF::Transform& t) {
        // Player/monster capsule shape
        const float radius = 0.75f;
        const float height = 1.5f;
        RFPhys::float3 p{ t.px, t.py, t.pz };
        RFPhys::quat   q{};
        (void)phys_.addCapsule(eid_u32(eid), radius, height, p, q, /*mass*/1.0f, /*group*/0x0001, /*mask*/0xFFFF, /*kinematic*/false);

        if (btRigidBody* rb = FindBodyByEntity(phys_, eid_u32(eid))) {
            rb->setActivationState(DISABLE_DEACTIVATION);
            rb->setAngularFactor(btVector3(0, 0, 1));   // yaw only
            rb->setLinearFactor(btVector3(1, 1, 1));    // allow Z movement
            rb->setGravity(btVector3(0, 0, -20));       // settle onto terrain
            rb->setDamping(0.05f, 0.10f);
            rb->setFriction(0.8f);
            rb->setRollingFriction(0.0f);
            rb->setSpinningFriction(0.0f);
            rb->setRestitution(0.0f);
            rb->setUserIndex((int)eid_u32(eid));
        }

        input_.erase(eid_u32(eid));
    }

    float ComputeSpawnZ(float x, float y) {
        auto* w = phys_.raw();
        if (!w) return 1.5f;
        const btVector3 from(x, y, 10000.0f);
        const btVector3 to(x, y, -10000.0f);
        btCollisionWorld::ClosestRayResultCallback cb(from, to);
        w->rayTest(from, to, cb);
        if (cb.hasHit()) return (float)cb.m_hitPointWorld.z() + 1.55f; // capsule center allowance
        return 1.5f;
    }

    RF::EntityID spawn_player_for(RiftNetTransport::ConnId conn) {
        RF::PlayerCreateParams pp{};
        pp.owner_id = RF::ClientID{ (uint32_t)conn };
        const float sx = 0.0f;
        const float sy = RFK::TOPDOWN_PLANE_Y;
        const float sz = ComputeSpawnZ(sx, sy);
        pp.initial_transform = RF::Transform{ sx, sy, sz, 0.0f };

        RF::EntityID id = state_.create_player(pp);
        spawn_physics_for(id, pp.initial_transform);
        owned_[conn] = { id };
        std::cout << "[spawn] conn=" << conn << " -> eid=" << eid_u32(id)
            << " at z=" << sz << "\n";
        return id;
    }

    void destroy_entity(RF::EntityID id) {
        phys_.removeBody(eid_u32(id));
        input_.erase(eid_u32(id));
        state_.destroy_entity(id);
        state_.flush_destruction_queue();
        auto it = std::find_if(ids_.begin(), ids_.end(),
            [&](const RF::EntityID& e) { return eid_u32(e) == eid_u32(id); });
        if (it != ids_.end()) { *it = ids_.back(); ids_.pop_back(); }
    }

    void handle_conn_events() {
        std::vector<RiftNetTransport::ConnEvent> ces;
        net_.drain_conn_events(ces);
        for (const auto& ev : ces) {
            if (ev.type == RiftNetTransport::ConnEvent::Connect) {
                const auto c = ev.conn;
                RF::EntityID eid = spawn_player_for(c);

                S2C::S2C_JoinSuccess ok{
                   static_cast<uint64_t>(eid_u32(eid)),
                   static_cast<uint16_t>(1'000'000 / RFK::DT_US),
                   RWire::kVersion,
                   0u
                };
                std::vector<uint8_t> bytes; RiftHandler::Pack(bytes, ok);
                net_.send_to(c, bytes.data(), (uint32_t)bytes.size());
                std::cout << "[connect] pre-spawned eid=" << eid_u32(eid)
                    << " for conn=" << c << "\n";
            }
            else {
                const auto c = ev.conn;
                auto it = owned_.find(c);
                if (it != owned_.end()) {
                    for (auto id : it->second) destroy_entity(id);
                    owned_.erase(it);
                }
                std::cout << "[conn] cleanup entities for conn=" << c << "\n";
            }
        }
    }

    // melee
    bool test_melee_capsule_sweep(RF::EntityID eid, float range_m = 2.5f) {
        auto* w = phys_.raw(); if (!w) return false;
        btRigidBody* rb = FindBodyByEntity(phys_, eid_u32(eid)); if (!rb) return false;

        constexpr btScalar kRadius = 0.75f;
        constexpr btScalar kHalfCyl = 0.75f;
        btCapsuleShapeZ capsule(kRadius, 2.0f * kHalfCyl);

        const btTransform& cur = rb->getWorldTransform();
        btTransform from = cur, to = cur;

        RF::Transform t{}; if (!state_.get_transform(eid, t)) return false;
        Shared::Vec3 fwd = { -std::sin(t.yaw), std::cos(t.yaw), 0.0f };
        btVector3 dir(fwd.x, fwd.y, 0.0f);
        to.setOrigin(cur.getOrigin() + dir.normalized() * range_m);

        IgnoreSelfSweep cb(from.getOrigin(), to.getOrigin(), (int)eid_u32(eid));
        w->convexSweepTest(&capsule, from, to, cb);

        if (cb.hasHit()) {
            const btVector3 hit = from.getOrigin().lerp(to.getOrigin(), cb.m_closestHitFraction);
            std::cout << "[melee] HIT eid=" << eid_u32(eid)
                << " frac=" << cb.m_closestHitFraction
                << " at=(" << hit.x() << "," << hit.y() << "," << hit.z() << ")\n";

            if (const btCollisionObject* co = cb.m_hitCollisionObject) {
                const int hitUser = co->getUserIndex();
                if (hitUser != 0 && hitUser != (int)eid_u32(eid)) {
                    RF::EntityID target = eid_from_u32(static_cast<uint32_t>(hitUser));
                    if (state_.apply_damage(target, eid, 15)) {
                        RF::StatsComponent s{};
                        if (state_.get_stats(target, s)) {
                            std::cout << "  [melee] dmg=15 -> target " << hitUser
                                << " hp=" << s.health << "\n";
                        }
                    }
                }
            }
            return true;
        }
        else {
            std::cout << "[melee] MISS eid=" << eid_u32(eid) << "\n";
            return false;
        }
    }

    // projectile
    bool test_projectile_raycast(RF::EntityID eid, const Shared::Vec3* aimTargetOpt, float range_m = 12.0f) {
        auto* w = phys_.raw(); if (!w) return false;
        btRigidBody* rb = FindBodyByEntity(phys_, eid_u32(eid)); if (!rb) return false;

        const btVector3 origin = rb->getWorldTransform().getOrigin() + btVector3(0, 0, 0.6f);
        btVector3 to;

        if (aimTargetOpt) {
            to = btVector3(aimTargetOpt->x, aimTargetOpt->y, aimTargetOpt->z);
        }
        else {
            RF::Transform t{}; if (!state_.get_transform(eid, t)) return false;
            Shared::Vec3 fwd = { -std::sin(t.yaw), std::cos(t.yaw), 0.0f };
            to = origin + btVector3(fwd.x, fwd.y, 0.0f).normalized() * range_m;
        }

        IgnoreSelfRay cb(origin, to, (int)eid_u32(eid));
        w->rayTest(origin, to, cb);
        if (cb.hasHit()) {
            const btVector3 hit = cb.m_hitPointWorld;
            std::cout << "[proj] HIT eid=" << eid_u32(eid)
                << " at=(" << hit.x() << "," << hit.y() << "," << hit.z() << ")\n";

            if (btRigidBody* hitRb = btRigidBody::upcast(const_cast<btCollisionObject*>(cb.m_collisionObject))) {
                btVector3 imp = (to - origin).normalized() * 2.0f;
                hitRb->applyCentralImpulse(imp);
                hitRb->activate(true);
            }
            return true;
        }
        else {
            std::cout << "[proj] MISS eid=" << eid_u32(eid) << "\n";
            return false;
        }
    }

    // riftstep
    void do_riftstep_physics_and_emit(RiftNetTransport::ConnId conn, RF::EntityID eid,
        const C2S::RiftStepActivationMsg& m) {
        auto* w = phys_.raw(); if (!w) return;
        btRigidBody* rb = FindBodyByEntity(phys_, eid_u32(eid)); if (!rb) return;

        RF::Transform t{}; if (!state_.get_transform(eid, t)) return;

        bool hasHint = false;
        auto resolve_dir = [&](bool& outHasHint)->Shared::Vec3 {
            outHasHint = (m.flags & C2S::RSF_HAS_HINT_TARGET) != 0;
            if (outHasHint) {
                return { m.client_hint_target.x - t.px,
                         m.client_hint_target.y - t.py,
                         m.client_hint_target.z - t.pz };
            }
            switch (m.directional_intent) {
            case C2S::RiftStepDirectionalIntent::Intentional_Forward:  return { -std::sin(t.yaw),  std::cos(t.yaw), 0.0f };
            case C2S::RiftStepDirectionalIntent::Intentional_Backward: return { std::sin(t.yaw), -std::cos(t.yaw), 0.0f };
            case C2S::RiftStepDirectionalIntent::Intentional_Left:     return { -std::cos(t.yaw), -std::sin(t.yaw), 0.0f };
            case C2S::RiftStepDirectionalIntent::Intentional_Right:    return { std::cos(t.yaw),  std::sin(t.yaw), 0.0f };
            default: return { std::sin(t.yaw), -std::cos(t.yaw), 0.0f };
            }
            };
        Shared::Vec3 dir = resolve_dir(hasHint);

        const float desired = 4.5f;
        btVector3 from = rb->getWorldTransform().getOrigin();
        btVector3 d(dir.x, dir.y, dir.z); if (d.fuzzyZero()) d = btVector3(0, 1, 0);
        btVector3 to = from + d.normalized() * desired;

        constexpr btScalar kRadius = 0.75f, kHalfCyl = 0.75f;
        btCapsuleShapeZ capsule(kRadius, 2.0f * kHalfCyl);
        btTransform tfFrom = rb->getWorldTransform(), tfTo = tfFrom; tfTo.setOrigin(to);
        IgnoreSelfSweep cb(tfFrom.getOrigin(), tfTo.getOrigin(), (int)eid_u32(eid));
        w->convexSweepTest(&capsule, tfFrom, tfTo, cb);

        btVector3 finalPos = to;
        if (cb.hasHit()) {
            finalPos = tfFrom.getOrigin().lerp(tfTo.getOrigin(), std::max(0.f, cb.m_closestHitFraction - 0.05f));
        }

        btTransform tf = rb->getWorldTransform();
        tf.setOrigin(finalPos);
        rb->setWorldTransform(tf);
        rb->setInterpolationWorldTransform(tf);
        rb->setLinearVelocity(btVector3(0, 0, rb->getLinearVelocity().getZ()));
        rb->activate(true);

        t.px = (float)finalPos.x(); t.py = (float)finalPos.y(); t.pz = (float)finalPos.z();
        state_.set_transform(eid, t);

        S2C::S2C_RiftStep out{};
        out.server_tick = static_cast<uint32_t>(current_tick_);
        out.instigator_entity_id = eid_u32(eid);
        out.actual_start_position = MetersToQPos3((float)tfFrom.getOrigin().x(), (float)tfFrom.getOrigin().y(), (float)tfFrom.getOrigin().z());
        out.calculated_target_position = MetersToQPos3((float)to.x(), (float)to.y(), (float)to.z());
        out.actual_final_position = MetersToQPos3((float)finalPos.x(), (float)finalPos.y(), (float)finalPos.z());
        out.cosmetic_travel_ms = 125;
        out.vfx_start_tag = out.vfx_travel_tag = out.vfx_end_tag = 0;
        out.entry_effects.clear(); out.exit_effects.clear();
        std::vector<uint8_t> bytes; RiftHandler::Pack(bytes, out);
        net_.send_to(conn, bytes.data(), (uint32_t)bytes.size());

        std::cout << "[rift] eid=" << eid_u32(eid)
            << " from=(" << (float)tfFrom.getOrigin().x() << "," << (float)tfFrom.getOrigin().y() << "," << (float)tfFrom.getOrigin().z() << ")"
            << " to=(" << (float)finalPos.x() << "," << (float)finalPos.y() << "," << (float)finalPos.z() << ")\n";
    }

    void print_window_stats(uint64_t tick, const SnapshotStatsLite& last_stats) {
        auto pct = [&](Perf::BudgetMeter& m)->std::pair<double, double> { return { m.pct_ms(0.95), m.pct_ms(0.99) }; };
        auto [p95_pump, p99_pump] = pct(budgets_.pump);
        auto [p95_disp, p99_disp] = pct(budgets_.dispatch);
        auto [p95_phys, p99_phys] = pct(budgets_.phys);
        auto [p95_snap, p99_snap] = pct(budgets_.snap);
        auto [p95_send, p99_send] = pct(budgets_.send);

        std::cout << "tick=" << tick << " last_frame_bytes=" << last_stats.frame_bytes << "\n";
        std::cout << "  window=[" << cnt_.window_start_tick << ".." << tick << "]"
            << " | avg_bytes/f=" << (cnt_.snapshot_bytes / RFK::LOG_WINDOW_TICKS) << "\n";
        std::cout << "  budgets avg_ms: pump=" << budgets_.pump.avg_ms()
            << " disp=" << budgets_.dispatch.avg_ms()
            << " phys=" << budgets_.phys.avg_ms()
            << " snap=" << budgets_.snap.avg_ms()
            << " send=" << budgets_.send.avg_ms()
            << (budgets_.degrade_compression ? " | DEG:cmp" : "")
            << (budgets_.degrade_interest ? " | DEG:int" : "")
            << "\n";
        std::cout << "  p95_ms: pump=" << p95_pump
            << " disp=" << p95_disp
            << " phys=" << p95_phys
            << " snap=" << p95_snap
            << " send=" << p95_send << "\n";
        std::cout << "  p99_ms: pump=" << p99_pump
            << " disp=" << p99_disp
            << " phys=" << p99_phys
            << " snap=" << p99_snap
            << " send=" << p99_send << "\n";
    }

    void reset_window_counters(uint64_t tick) {
        cnt_.window_start_tick = tick + 1;
        cnt_.snapshot_bytes = 0;
        cnt_.snapshot_entities = 0;
    }

private:
    // Build terrain set from env + directory scan
    bool build_terrain_from_env() {
        const char* rootEnv = std::getenv("RIFT_TERRAIN_ROOT");
        const char* resEnv = std::getenv("RIFT_TERRAIN_RES");
        const char* mpsEnv = std::getenv("RIFT_TERRAIN_MPS");
        const char* patEnv = std::getenv("RIFT_TERRAIN_PATTERN");
        const char* rngEnv = std::getenv("RIFT_TERRAIN_HEIGHTRNG");
        const char* hofEnv = std::getenv("RIFT_TERRAIN_HOFF");
        const char* prfEnv = std::getenv("RIFT_TERRAIN_PREFERRAW");

        std::string root = rootEnv ? rootEnv : "Terrains";
        int   res = resEnv ? std::max(2, atoi(resEnv)) : 4096;      // 4k default
        float mps = mpsEnv ? (float)atof(mpsEnv) : 1.0f;            // meters/sample
        std::string pattern = patEnv ? patEnv : "{x}_{y}";           // used if PathFor is needed
        float hrng = rngEnv ? (float)atof(rngEnv) : 300.0f;          // only for PNG/RAW16
        float hoff = hofEnv ? (float)atof(hofEnv) : 0.0f;            // only for PNG/RAW16
        bool  pref = prfEnv ? (atoi(prfEnv) != 0) : true;

        // TerrainService init
        // pngPattern can be anything or empty; we won’t use it unless PNGs exist.
        terrain_.Init(root, mps, res,
            /*pngPattern*/ pattern + ".png",
            /*rawPattern*/ pattern, /*preferRaw*/ pref,
            /*heightRangeMeters*/ hrng, /*heightOffsetMeters*/ hoff,
            /*noiseSeed*/ 1337ull);

        // Scan directory for all (x,y)
        std::vector<TerrainTileKey> keys = TerrainScan::FindTilesInDir(root);
        if (keys.empty()) {
            // If none parsed, still try to load 0,0 (single-file case where PathFor matches)
            keys.push_back({ 0,0 });
        }

        auto* w = phys_.raw();
        if (!w) return false;

        int loaded = 0;
        for (const auto& k : keys) {
            const TerrainTile& tile = terrain_.GetOrBuild(k);
            if (tile.heights.empty()) continue;
            TerrainBulletObjects objs = terrain_.AddToBulletWorld(tile, w, /*upAxis*/2, /*friction*/0.9f);
            if (objs.body) { terrain_bodies_.push_back(objs); ++loaded; }
        }
        std::cout << "[terrain] loaded tiles=" << loaded
            << " root='" << root << "' res=" << res
            << " mps=" << mps << "\n";
        return loaded > 0;
    }

private:
    // clock + state + snapshot + net
    RFT::RtClock clock_{};
    RF::RiftState state_{};
    std::vector<uint8_t> frame_{};
    RiftNetTransport net_{};

    // physics world
    RFPhys::World phys_{};

    // new systems
    std::unique_ptr<RiftAbilities::Module> abilities_{};
    std::unique_ptr<ServerAbilitiesBus>    abilities_bus_{};

    // Terrain service + Bullet bodies for lifetime mgmt
    TerrainService terrain_{};
    std::vector<TerrainBulletObjects> terrain_bodies_{};

    RiftNetTransport::ConnId current_conn_{ 0 };
    uint64_t last_snapshot_tick_{ 0 };

    std::vector<RF::EntityID> ids_{};
    std::unordered_map<uint32_t, InputState> input_{};
    std::unordered_map<RiftNetTransport::ConnId, std::vector<RF::EntityID>> owned_{};

    struct Counters {
        uint64_t window_start_tick = 0;
        uint64_t snapshot_bytes = 0;
        uint64_t snapshot_entities = 0;
        size_t   frames_sent_start = 0;
    } cnt_{};

#if RFS_HAS_SELF_CHECK
    RiftSelfCheck selfcheck_{};
#endif

    Perf::Budgets budgets_{};
};

// ===================== main() =====================
int main() {
    RiftNet::Logging::Logger::Init();
    TimerResolutionScope _hires(1);
    std::cout << "--- RiftSyncServer (TerrainService RAW32 tiling) ---\n";
    try {
        RiftSyncServer server;

        if (!server.init(RFK::DT_US, 0)) { std::cerr << "ERROR: init failed\n"; return 1; }
        if (!server.start_network(RFK::LISTEN_PORT)) { std::cerr << "ERROR: network init failed\n"; return 2; }
        server.spawn_entities(RFK::ENTS);

        const double hertz = 1'000'000.0 / RFK::DT_US;
        std::cout << "Starting loop at " << hertz << " Hz. Press ENTER to stop.\n";
        std::jthread loop([&](std::stop_token st) {
            const auto tick_dur = std::chrono::microseconds(RFK::DT_US);
            while (!st.stop_requested()) {
                auto t0 = std::chrono::steady_clock::now();
                server.tick_once();
                auto t1 = std::chrono::steady_clock::now();
                auto el = t1 - t0; if (el < tick_dur) std::this_thread::sleep_for(tick_dur - el);
            }
            });
        std::cin.get();
        loop.request_stop();
        std::cout << "Server shut down cleanly.\n";
        return 0;
    }
    catch (const std::exception& e) { std::cerr << "Fatal exception: " << e.what() << "\n"; }
    catch (...) { std::cerr << "Fatal exception: unknown\n"; }
    return 99;
}
