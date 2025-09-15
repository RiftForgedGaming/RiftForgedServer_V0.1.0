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

// ---- Physics/Net toggles ----
#define RF_PHYS_SLEEP_ENABLE            1   // let dynamics sleep when idle
#define RF_PHYS_FILTER_DYN_DYN          0   // 0 = collide with everything (dyn-dyn ON)
#define RF_PHYS_SOLVER_TWEAKS           1   // cheaper solver/dispatcher defaults
#define RF_PHYS_ENABLE_CCD_FOR_CAPSULES 0   // 0: off for capsules unless you really need it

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
#include <condition_variable>
#include <deque>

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
#include "include/RiftState/RiftState.hpp"         // RF::RiftState API (uses your Entity.hpp internally)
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
#include <BulletCollision/CollisionShapes/btCapsuleShape.h> // explicit for capsule Z

// === Abilities ===
#include "include/RiftAbilities/RiftAbilities.hpp"
#include "include/RiftAbilities/AbilityIDs.hpp"

namespace RH = ::RiftHandler;
namespace C2S = ::RiftHandler::C2S;
namespace S2C = ::RiftHandler::S2C;
namespace Shared = ::RiftHandler::Shared;
namespace RWire = ::RiftHandler::Wire;

// ===================== Config =====================
namespace RFK {
    static constexpr uint32_t DT_US = 6666;       // ~150 Hz outer tick
    static constexpr uint32_t ENTS = 0;
    static constexpr uint32_t LOG_WINDOW_TICKS = 200;

    // Network snapshot cadence (effective now)
    static constexpr uint32_t SNAPSHOT_HZ = 50;   // try 30 if you want even more headroom
    static constexpr size_t   SNAP_RESERVE_BYTES = 8192;

    static constexpr float    TOPDOWN_PLANE_Y = 0.f; // Z-up
    static constexpr float    INPUT_SPEED = 4.0f;
    static constexpr uint16_t LISTEN_PORT = 8888;

    static constexpr bool     DEMO_AUTOPILOT = false;

    // Physics fixed-step (60 Hz)
    static constexpr double   PHYS_HZ = 75.0;
    static constexpr uint64_t PHYS_STEP_US = (uint64_t)(1'000'000.0 / PHYS_HZ + 0.5);
    static constexpr int      PHYS_MAX_CATCHUP = 4; // safety clamp

    // AOI — **strictly 150 m radius around players**
    static constexpr float    AOI_CELL_M = 64.0f;   // grid size
    static constexpr float    AOI_RADIUS_M = 75.0;  // hard cap radius
    static constexpr uint32_t AOI_MAX_ENTS = 250;     // cap per snapshot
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

// ============== Snapshot frame ==============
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

        RiftHandler::EntityView v{};
        v.id = eid_u32(id);
        v.px = t.px; v.py = t.py; v.pz = t.pz; v.yaw = t.yaw;
        v.anim_state = (uint16_t(hp8) << 8) | uint16_t(will8);
        views.push_back(v);
        });
    std::sort(views.begin(), views.end(), [](const auto& a, const auto& b) { return a.id < b.id; });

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

static bool build_snapshot_for_ids(RF::RiftState& s,
    const std::vector<RF::EntityID>& include_ids,
    std::vector<uint8_t>& out_frame,
    SnapshotStatsLite* stats)
{
    using RiftHandler::EntityView;
    std::vector<EntityView> views; views.reserve(include_ids.size());

    for (auto eid : include_ids) {
        RF::Transform t{}; if (!s.get_transform(eid, t)) continue;

        uint8_t hp8 = 0, will8 = 0;
        if (RF::StatsComponent sc{}; s.get_stats(eid, sc)) {
            hp8 = (uint8_t)std::clamp(sc.health, 0, 255);
            will8 = (uint8_t)std::clamp(sc.will, 0, 255);
        }

        EntityView v{};
        v.id = eid_u32(eid);
        v.px = t.px; v.py = t.py; v.pz = t.pz; v.yaw = t.yaw;
        v.anim_state = (uint16_t(hp8) << 8) | uint16_t(will8);
        views.push_back(v);
    }
    std::sort(views.begin(), views.end(), [](const auto& a, const auto& b) { return a.id < b.id; });

    RiftHandler::S2C_Snapshot_Header hdr{ 0u, 0u, (uint16_t)views.size() };
    std::vector<uint8_t> payload(18u + (uint32_t)views.size() * 22u);
    uint32_t pay_len = 0;
    auto st = RiftHandler::encode_s2c_snapshot(hdr, views.data(), (uint16_t)views.size(),
        payload.data(), (uint32_t)payload.size(), &pay_len);
    if (st != RiftHandler::Status::OK) return false;

    out_frame.clear(); out_frame.reserve(8 + pay_len);
    RWire::Header hh{ (uint16_t)RWire::Kind::S2C_Snapshot, RWire::kVersion, (uint32_t)pay_len };
    RWire::PackHeader(out_frame, hh);
    out_frame.insert(out_frame.end(), payload.data(), payload.data() + pay_len);

    if (stats) stats->frame_bytes = (uint32_t)out_frame.size();
    return true;
}

static inline S2C::QPos3 MetersToQPos3(float x, float y, float z) {
    auto q = [](float m) -> int32_t { return (int32_t)std::llround(m * 100.0f); };
    return S2C::QPos3{ q(x), q(y), q(z) };
}

// ===================== RiftNet transport =====================
class RiftNetTransport {
public:
    using ConnId = uint32_t;
    RiftNetTransport() = default;
    ~RiftNetTransport() {
        // Stop TX thread first (it may be waiting on cv)
        tx_thread_.request_stop();
        { std::lock_guard<std::mutex> lk(tx_mtx_); }
        tx_cv_.notify_all();
        if (server_) { rift_server_stop(server_); rift_server_destroy(server_); }
    }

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
                if (rr == RIFT_SUCCESS) {
                    std::cout << "RiftNet: listening on " << addr << ":" << port << "\n";
                    tx_thread_ = std::jthread([this](std::stop_token st) { tx_loop(st); });
                    return true;
                }
                std::cerr << "RiftNet: start failed (code=" << (int)rr << ") on " << addr << ":" << port << ", retrying...\n";
                rift_server_destroy(server_); server_ = nullptr; ++port;
            }
        }
        std::cerr << "RiftNet: ERROR — unable to bind/start after retries.\n";
        return false;
    }

    struct Packet { ConnId conn; bool resolved; std::vector<uint8_t> bytes; };
    struct ConnEvent { enum Type { Connect, Disconnect } type; ConnId conn; };

    void drain_packets(std::vector<Packet>& out) { std::lock_guard<std::mutex> lk(inbox_mtx_); out.swap(inbox_); }
    void drain_conn_events(std::vector<ConnEvent>& o) { std::lock_guard<std::mutex> lk(conn_mtx_);  o.swap(conn_events_); }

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

    // ---- AOI snapshot paths ----
    void get_active_conns(std::vector<ConnId>& out) {
        std::lock_guard<std::mutex> lk(conn_mtx_);
        out.assign(conns_active_.begin(), conns_active_.end());
    }

    void send_snapshot_broadcast(const std::vector<uint8_t>& frame) {
        if (!server_ || frame.empty()) return;
        {
            std::lock_guard<std::mutex> lk(tx_mtx_);
            while (txq_.size() >= 2) txq_.pop_front();
            txq_.push_back(TxItem::Broadcast(frame));
        }
        tx_cv_.notify_one();
    }

    void send_snapshot_to(ConnId conn, const std::vector<uint8_t>& frame) {
        if (!server_ || frame.empty() || conn == 0) return;
        {
            std::lock_guard<std::mutex> lk(tx_mtx_);
            while (txq_.size() >= 4) txq_.pop_front(); // small lossy queue
            txq_.push_back(TxItem::Unicast(conn, frame));
        }
        tx_cv_.notify_one();
    }

    size_t frames_sent() const { return frames_sent_; }
    size_t bytes_sent()  const { return bytes_sent_; }

private:
    struct TxItem {
        enum class Type { Broadcast, Unicast } type;
        ConnId conn{ 0 };
        std::vector<uint8_t> frame;
        static TxItem Broadcast(const std::vector<uint8_t>& f) { TxItem i; i.type = Type::Broadcast; i.frame = f; return i; }
        static TxItem Unicast(ConnId c, const std::vector<uint8_t>& f) { TxItem i; i.type = Type::Unicast; i.conn = c; i.frame = f; return i; }
    };
    std::deque<TxItem> txq_;

    void tx_loop(std::stop_token st) {
        for (;;) {
            TxItem item;
            {
                std::unique_lock<std::mutex> lk(tx_mtx_);
                tx_cv_.wait(lk, [&] { return !txq_.empty() || st.stop_requested(); });
                if (st.stop_requested() && txq_.empty()) break;
                item = std::move(txq_.front());
                txq_.pop_front();
            }
            if (!server_ || item.frame.empty()) continue;

            if (item.type == TxItem::Type::Broadcast) {
                rift_server_broadcast(server_, item.frame.data(), (uint32_t)item.frame.size());
                std::lock_guard<std::mutex> lock(conn_mtx_);
                frames_sent_ += conns_active_.size();
                bytes_sent_ += item.frame.size() * conns_active_.size();
            }
            else {
                // map stable conn -> raw
                RiftClientId raw{};
                {
                    std::lock_guard<std::mutex> lk(map_mtx_);
                    auto it = conn2raw_.find(item.conn);
                    if (it == conn2raw_.end()) continue;
                    raw = it->second;
                }
                rift_server_send(server_, raw, item.frame.data(), (uint32_t)item.frame.size());
                frames_sent_ += 1;
                bytes_sent_ += item.frame.size();
            }
        }
    }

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

    // TX worker
    std::jthread tx_thread_;
    std::mutex tx_mtx_;
    std::condition_variable tx_cv_;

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
static bool RaycastGroundZ(btDynamicsWorld* w, float x, float y, float& outGroundZ) {
    if (!w) return false;
    const btVector3 from(x, y, btScalar(+50000));
    const btVector3 to(x, y, btScalar(-50000));
    struct OnlyStatics : btCollisionWorld::ClosestRayResultCallback {
        OnlyStatics(const btVector3& f, const btVector3& t) : btCollisionWorld::ClosestRayResultCallback(f, t) {
            m_collisionFilterGroup = btBroadphaseProxy::DefaultFilter;
            m_collisionFilterMask = btBroadphaseProxy::StaticFilter
                | btBroadphaseProxy::DefaultFilter
                | btBroadphaseProxy::AllFilter;
        }
    } cb(from, to);
    w->rayTest(from, to, cb);
    if (!cb.hasHit()) return false;
    outGroundZ = (float)cb.m_hitPointWorld.getZ();
    return true;
}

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

static constexpr float kCapsuleRadius = 0.75f;
static constexpr float kCapsuleCylHeight = 1.5f;
static constexpr float kSpawnSkin = 0.10f;
static inline float CapsuleCenterOffset() { return 0.5f * kCapsuleCylHeight + kCapsuleRadius + kSpawnSkin; }

static bool SweepCapsuleDown(btDynamicsWorld* w, float x, float y, float& outCenterZ) {
    if (!w) return false;
    btCapsuleShapeZ cap(kCapsuleRadius, kCapsuleCylHeight);
    cap.setMargin(btScalar(0.0));
    btTransform from, to; from.setIdentity(); to.setIdentity();
    from.setOrigin(btVector3(x, y, 1000.0)); to.setOrigin(btVector3(x, y, -1000.0));
    btCollisionWorld::ClosestConvexResultCallback cb(from.getOrigin(), to.getOrigin());
    cb.m_collisionFilterMask = 0xFFFF;
    w->convexSweepTest(static_cast<const btConvexShape*>(&cap), from, to, cb);
    float rayGroundZ; const bool rayOk = RaycastGroundZ(w, x, y, rayGroundZ);
    if (cb.hasHit()) {
        const float sweepCenterZ = (float)(from.getOrigin().getZ()
            + (to.getOrigin().getZ() - from.getOrigin().getZ()) * cb.m_closestHitFraction);
        if (rayOk && std::fabs((rayGroundZ + CapsuleCenterOffset()) - sweepCenterZ) > 1.0f) {
            outCenterZ = rayGroundZ + CapsuleCenterOffset(); return true;
        }
        outCenterZ = sweepCenterZ + 0.02f; return true;
    }
    if (rayOk) { outCenterZ = rayGroundZ + CapsuleCenterOffset(); return true; }
    return false;
}

static bool SnapCapsuleToGround(btDynamicsWorld* w, btRigidBody* rb) {
    if (!w || !rb) return false;
    const btTransform cur = rb->getWorldTransform();
    const btVector3 o = cur.getOrigin();
    float groundZ; if (!RaycastGroundZ(w, (float)o.x(), (float)o.y(), groundZ)) return false;
    btTransform tf = cur; tf.setOrigin(btVector3(o.x(), o.y(), groundZ + CapsuleCenterOffset()));
    rb->setWorldTransform(tf); rb->setInterpolationWorldTransform(tf);
    rb->setLinearVelocity(btVector3(0, 0, 0)); rb->activate(true);
    return true;
}

struct SpawnPoint { float x, y, z; bool ok; };
static SpawnPoint FindSafeSpawn(btDynamicsWorld* w, float x0, float y0, float maxRadius = 50.f) {
    if (!w) return { x0, y0, CapsuleCenterOffset(), false };
    float z; if (SweepCapsuleDown(w, x0, y0, z)) return { x0, y0, z, true };
    const float step = 1.0f, golden = 2.39996323f; const int N = (int)((maxRadius / step) * (maxRadius / step));
    for (int i = 1; i <= N; ++i) {
        float r = step * std::sqrt((float)i), a = golden * i;
        float x = x0 + r * std::cos(a), y = y0 + r * std::sin(a);
        if (SweepCapsuleDown(w, x, y, z)) return { x, y, z, true };
    }
    return { x0, y0, CapsuleCenterOffset(), false };
}

// === tiny 3-field header parser (LE) for fast-path ===
static inline uint16_t rf_le16(const uint8_t* p) { return (uint16_t)p[0] | (uint16_t(p[1]) << 8); }
static inline uint32_t rf_le32(const uint8_t* p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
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

// --- little-endian pack helpers (server->client raw frames) ---
static inline void rf_pack_le64(std::vector<uint8_t>& out, uint64_t v) {
    for (int i = 0; i < 8; ++i) out.push_back(static_cast<uint8_t>((v >> (i * 8)) & 0xFF));
}

// ===================== RAW32 directory scan helpers =====================
namespace TerrainScan {
    using Key = TerrainTileKey;
    static bool ParseXYPatterned(const std::string& pattern, const std::string& stem, int& x, int& y) {
        {
            std::regex re(R"(.*?x(-?\d+)[\-_]?y(-?\d+).*)", std::regex::icase);
            std::smatch m; if (std::regex_match(stem, m, re)) { x = std::stoi(m[1]); y = std::stoi(m[2]); return true; }
        }
        const size_t px = pattern.find("{x}"); const size_t py = pattern.find("{y}");
        if (px != std::string::npos && py != std::string::npos) {
            const bool firstIsX = px < py;
            std::regex re(R"(.*?(-?\d+)[^0-9]+(-?\d+).*)"); std::smatch m;
            if (std::regex_match(stem, m, re)) {
                int a = std::stoi(m[1]), b = std::stoi(m[2]);
                if (firstIsX) { x = a; y = b; }
                else { y = a; x = b; } return true;
            }
        }
        return false;
    }
    static std::vector<Key> FindTilesInDir(const std::filesystem::path& root, const std::string& pattern) {
        std::vector<Key> out; if (!std::filesystem::exists(root)) return out;
        std::unordered_set<int64_t> seen;
        auto makeKey = [&](int x, int y) { Key k{ x, y }; const int64_t kk = TerrainKey(k.x, k.y); if (seen.insert(kk).second) out.push_back(k); };
        for (auto& e : std::filesystem::directory_iterator(root)) {
            if (!e.is_regular_file()) continue; auto p = e.path();
            const bool ok = !p.has_extension() || p.extension() == ".raw" || p.extension() == ".r32" || p.extension() == ".bin" || p.extension() == ".png";
            if (!ok) continue;
            int x = 0, y = 0; if (ParseXYPatterned(pattern, p.stem().string(), x, y)) makeKey(x, y);
        }
        std::sort(out.begin(), out.end(), [](const Key& a, const Key& b) { return a.y != b.y ? a.y < b.y : a.x < b.x; });
        return out;
    }
}

// ===================== Abilities bus adapter =====================
struct ServerAbilitiesBus : public RiftAbilities::IBus {
    struct Backref { std::unordered_map<uint32_t, std::vector<RF::EntityID>>* owned; RiftNetTransport* net; } ref;
    explicit ServerAbilitiesBus(Backref r) : ref(r) {}
    bool conn_to_player(uint32_t conn, RF::EntityID& out) override {
        auto& owned = *ref.owned; auto it = owned.find(conn); if (it == owned.end() || it->second.empty()) return false; out = it->second.front(); return true;
    }
    void send_to(uint32_t conn, const std::vector<uint8_t>& bytes) override { ref.net->send_to(conn, bytes.data(), (uint32_t)bytes.size()); }
};

// ===== Ability Will cost table =====
static int WillCostForAbility(uint32_t ability_id) {
    using namespace RiftAbilities;
    switch (ability_id) {
    case A_PLAYER_SOLAR_L1_SOLAR_BURST: return 20;
    default: return 10;
    }
}

// ===================== Minimal AOI Grid =====================
struct AoiGrid {
    struct CellCoord { int x, y; };
    static inline CellCoord cell_of(float px, float py) {
        const float s = RFK::AOI_CELL_M;
        return { (int)std::floor(px / s), (int)std::floor(py / s) };
    }
    static inline int64_t pack(int cx, int cy) { return (int64_t(cx) << 32) ^ (uint32_t)cy; }

    // cell -> entity list
    std::unordered_map<int64_t, std::vector<uint32_t>> cell2ents;
    // entity -> packed cell
    std::unordered_map<uint32_t, int64_t> ent2cell;

    void on_spawn(uint32_t eid, float px, float py) { move(eid, px, py); }
    void on_despawn(uint32_t eid) {
        auto it = ent2cell.find(eid);
        if (it == ent2cell.end()) return;
        const int64_t key = it->second; ent2cell.erase(it);
        auto itc = cell2ents.find(key);
        if (itc == cell2ents.end()) return;
        auto& v = itc->second;
        v.erase(std::remove(v.begin(), v.end(), eid), v.end());
        if (v.empty()) cell2ents.erase(itc);
    }
    void move(uint32_t eid, float px, float py) {
        const auto cc = cell_of(px, py);
        const int64_t key = pack(cc.x, cc.y);
        auto it = ent2cell.find(eid);
        if (it != ent2cell.end() && it->second == key) return; // stayed in same cell

        // remove from old
        if (it != ent2cell.end()) {
            auto itc = cell2ents.find(it->second);
            if (itc != cell2ents.end()) {
                auto& v = itc->second;
                v.erase(std::remove(v.begin(), v.end(), eid), v.end());
                if (v.empty()) cell2ents.erase(itc);
            }
        }
        // add to new
        ent2cell[eid] = key;
        cell2ents[key].push_back(eid);
    }

    // Gather entity IDs inside a circle (cx,cy,r). Returns <= max_out; unsorted (distance filter later).
    void query_circle(float cx, float cy, float radius,
        uint32_t max_out, std::vector<uint32_t>& out_ids) const
    {
        out_ids.clear();
        const float s = RFK::AOI_CELL_M;
        const int minx = (int)std::floor((cx - radius) / s);
        const int maxx = (int)std::floor((cx + radius) / s);
        const int miny = (int)std::floor((cy - radius) / s);
        const int maxy = (int)std::floor((cy + radius) / s);

        for (int cyi = miny; cyi <= maxy; ++cyi) {
            for (int cxi = minx; cxi <= maxx; ++cxi) {
                const int64_t key = pack(cxi, cyi);
                auto itc = cell2ents.find(key);
                if (itc == cell2ents.end()) continue;
                const auto& v = itc->second;
                for (uint32_t eid : v) {
                    out_ids.push_back(eid);
                    if (out_ids.size() >= max_out) return;
                }
            }
        }
    }
};

// ============== Server =====================
class RiftSyncServer : public RiftServerDispatch::IHandlers {
public:
    RiftSyncServer() = default;

    uint64_t current_tick_{ 0 };
    uint64_t next_snapshot_tick_{ 0 };
    uint32_t snapshot_period_ticks_{ 1 };
    uint64_t last_send_ns_{ 0 }; // optional: backpressure guard

    // Physics accumulator state
    uint64_t phys_accum_us_{ 0 };

    // AOI
    AoiGrid aoi_;

    bool init(uint32_t dt_us, uint64_t start_tick) {
        clock_.init(dt_us, start_tick);
        frame_.reserve(RFK::SNAP_RESERVE_BYTES);

        // compute snapshot period in *server ticks*
        const double sim_hz = 1'000'000.0 / double(clock_.dt_us());
        const double period_ticks = std::max(1.0, std::round(sim_hz / double(RFK::SNAPSHOT_HZ)));
        snapshot_period_ticks_ = (uint32_t)period_ticks;
        next_snapshot_tick_ = start_tick;  // send first frame immediately

        // ---- Physics world (Z-up)
        RFPhys::World::CreateDesc physDesc{};
        physDesc.gravity = { 0, 0, -9.81f };
        physDesc.enableMultithread = true;
        physDesc.solverPoolSize = 12;
        if (!phys_.init(physDesc)) { std::cerr << "[phys] init failed\n"; return false; }

#if RF_PHYS_SOLVER_TWEAKS
        if (auto* w = phys_.raw()) {
            btContactSolverInfo& si = w->getSolverInfo();
            si.m_numIterations = 6;
            si.m_splitImpulse = 1;
            si.m_solverMode |= SOLVER_SIMD;
            si.m_solverMode &= ~SOLVER_USE_2_FRICTION_DIRECTIONS;

            btDispatcherInfo& di = w->getDispatchInfo();
            di.m_enableSatConvex = true;
            di.m_useContinuous = false;
        }
#endif

        // ---- TerrainService: load RAW32 grid and attach to Bullet
        if (!build_terrain_from_env()) { std::cerr << "[terrain] WARNING: no tiles loaded; using empty flat world.\n"; }
        for (auto& tb : terrain_bodies_) {
            btCollisionObject* o = tb.body; auto* rb = btRigidBody::upcast(o);
            auto* sh = o ? o->getCollisionShape() : nullptr;
            auto* h = o ? o->getBroadphaseHandle() : nullptr;
            std::cout << "[terrain-dump] rigid=" << (rb ? 1 : 0)
                << " flags=" << (o ? o->getCollisionFlags() : -1)
                << " group=" << (h ? h->m_collisionFilterGroup : -1)
                << " mask=" << (h ? h->m_collisionFilterMask : -1)
                << " shape=" << (sh ? sh->getName() : "<null>") << "\n";
        }

        // ---- Abilities wiring
        abilities_bus_ = std::make_unique<ServerAbilitiesBus>(ServerAbilitiesBus::Backref{ &owned_, &net_ });
        abilities_ = std::make_unique<RiftAbilities::Module>(state_, phys_, *abilities_bus_);

        state_.set_on_despawn([this](RF::EntityID id) {
            // AOI out first
            aoi_.on_despawn(eid_u32(id));
            // then usual cleanup
            phys_.removeBody(eid_u32(id));
            input_.erase(eid_u32(id));
            auto it = std::find_if(ids_.begin(), ids_.end(), [&](RF::EntityID e) { return eid_u32(e) == eid_u32(id); });
            if (it != ids_.end()) { *it = ids_.back(); ids_.pop_back(); }
            });

        cnt_.window_start_tick = start_tick;
        cnt_.frames_sent_start = net_.frames_sent();
        budgets_.begin_window(RFK::LOG_WINDOW_TICKS);
        return true;
    }

    bool start_network(uint16_t port) { return net_.init(port); }

    void spawn_entities(uint32_t n) {
        auto* w = phys_.raw();
        float sx = 0.0f, sy = RFK::TOPDOWN_PLANE_Y, searchR = 50.0f;
        pick_xy_over_terrain(sx, sy, searchR);

        for (uint32_t i = 0; i < n; ++i) {
            const float off = 1.25f * float(i);
            SpawnPoint sp = FindSafeSpawn(w, sx + off, sy, std::max(searchR, 50.0f));

            RF::MonsterCreateParams mp{};
            mp.archetype_id = RF::ArchetypeID{ 1 };
            mp.initial_transform = RF::Transform{ sp.x, sp.y, sp.z, 0.0f };
            mp.level = 1 + (i % 5);

            RF::EntityID id = state_.create_monster(mp);
            ids_.push_back(id);
            spawn_physics_for(id, mp.initial_transform);
        }
        std::cout << "Spawned " << n << " entities (safe-probed)\n";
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

        // Step physics via fixed 60 Hz accumulator
        {
            uint64_t total_ns = 0;
            int steps = 0;
            phys_accum_us_ += clock_.dt_us();

            while (phys_accum_us_ >= RFK::PHYS_STEP_US && steps < RFK::PHYS_MAX_CATCHUP) {
                const float fixedDt = float(RFK::PHYS_STEP_US) * 1e-6f;
                ScopeTimer PT;
                phys_.step(fixedDt, /*maxSubsteps*/1, /*fixedTimeStep*/fixedDt);
                total_ns += PT.elapsed_ns();
                phys_accum_us_ -= RFK::PHYS_STEP_US;
                ++steps;
            }
            if (steps == RFK::PHYS_MAX_CATCHUP && phys_accum_us_ >= RFK::PHYS_STEP_US) {
                phys_accum_us_ = 0; // prevent spiral-of-death
            }
            budgets_.phys.sample(total_ns);
        }

        // Pull poses back + update AOI membership
        state_.for_each_entity([&](RF::EntityID e) {
            const uint32_t id = eid_u32(e);
            btRigidBody* rb = FindBodyByEntity(phys_, id);
            if (!rb) return;
            const btTransform& bt = rb->getWorldTransform();
            const btVector3 o = bt.getOrigin();
            RF::Transform t{}; if (!state_.get_transform(e, t)) return;
            t.px = (float)o.x(); t.py = (float)o.y(); t.pz = (float)o.z();
            state_.set_transform(e, t);
            // AOI: track cell by XY
            aoi_.move(id, t.px, t.py);
            });

        // Build + send AOI snapshots — **only at SNAPSHOT_HZ**
        if (t >= next_snapshot_tick_) {
            next_snapshot_tick_ = t + snapshot_period_ticks_;

            // Copy active connections
            std::vector<RiftNetTransport::ConnId> conns;
            net_.get_active_conns(conns);

            uint64_t total_snap_ns = 0;
            uint64_t total_send_ns = 0;

            for (auto conn : conns) {
                // AOI center: player's transform (first owned)
                auto it = owned_.find(conn);
                if (it == owned_.end() || it->second.empty()) continue;
                const RF::EntityID player = it->second.front();

                RF::Transform pt{};
                if (!state_.get_transform(player, pt)) continue;

                // Query AOI cells quickly, then **strict distance filter to 150 m**
                std::vector<uint32_t> candidates;
                aoi_.query_circle(pt.px, pt.py, RFK::AOI_RADIUS_M, RFK::AOI_MAX_ENTS * 2, candidates);

                std::vector<RF::EntityID> include;
                include.reserve(std::min<size_t>(RFK::AOI_MAX_ENTS, candidates.size() + 1));

                const float r2 = RFK::AOI_RADIUS_M * RFK::AOI_RADIUS_M;
                auto try_add = [&](uint32_t eid_u) {
                    RF::Transform tt{};
                    RF::EntityID ee = eid_from_u32(eid_u);
                    if (!state_.get_transform(ee, tt)) return;
                    const float dx = tt.px - pt.px, dy = tt.py - pt.py;
                    if ((dx * dx + dy * dy) <= r2) include.push_back(ee);
                    };

                // Always include the player first
                include.push_back(player);

                for (uint32_t eid_u : candidates) {
                    if (eid_u == eid_u32(player)) continue;
                    if (include.size() >= RFK::AOI_MAX_ENTS) break;
                    try_add(eid_u);
                }

                // Build + send per-conn snapshot
                SnapshotStatsLite stats{};
                std::vector<uint8_t> frame_local;

                {
                    Perf::ScopeTimer TT;
                    (void)build_snapshot_for_ids(state_, include, frame_local, &stats);
                    total_snap_ns += TT.elapsed_ns();
                }
                frame_ = frame_local; // keep for logging
                cnt_.snapshot_bytes += stats.frame_bytes;

                {
                    Perf::ScopeTimer TT;
                    net_.send_snapshot_to(conn, frame_local);
                    total_send_ns += TT.elapsed_ns();
                }
            }

            budgets_.snap.sample(total_snap_ns);
            budgets_.send.sample(total_send_ns);

            last_snapshot_tick_ = t;
        }

#if RFS_HAS_SELF_CHECK
        if (!ids_.empty()) {/* hooks */ }
#endif

        if ((t > 0) && (t % RFK::LOG_WINDOW_TICKS) == 0ull) {
            budgets_.end_window_apply();
            print_window_stats(t);
            reset_window_counters(t);
            budgets_.begin_window(RFK::LOG_WINDOW_TICKS);
        }
        clock_.step();
    }

    void shutdown() {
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
            std::cout << "[rift] recv intent=" << (int)m.directional_intent << " conn=" << current_conn_ << "\n";
            return;
        }
        do_riftstep_physics_and_emit(current_conn_, eid, m);
        arm_riftstep_cd(eid, 1.25);
    }

    void On(const C2S::BasicAttackIntentMsg& /*m*/) override {
        auto it = owned_.find(current_conn_);
        if (it == owned_.end() || it->second.empty()) return;
        const RF::EntityID eid = it->second.front();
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
        // Body = 16 bytes: [0..7] echoed client ts (u64), [8..15] server ms (u64)
        const uint64_t client_ts_ms = m.client_timestamp_ms;
        const uint64_t server_ms =
            static_cast<uint64_t>((current_tick_ * static_cast<uint64_t>(clock_.dt_us())) / 1000ull);

        std::vector<uint8_t> frame;
        frame.reserve(8 + 16);
        RWire::Header hh{
            static_cast<uint16_t>(RWire::Kind::S2C_Pong),
            RWire::kVersion,
            16u
        };
        RWire::PackHeader(frame, hh);
        rf_pack_le64(frame, client_ts_ms);
        rf_pack_le64(frame, server_ms);
        net_.send_to(current_conn_, frame.data(), static_cast<uint32_t>(frame.size()));
    }

    void On(const C2S::JoinRequestMsg& /*m*/) override {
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
        if (it == owned_.end() || it->second.empty()) return true;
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
        const float radius = 0.75f;
        const float height = 1.5f;
        RFPhys::float3 p{ t.px, t.py, t.pz };
        RFPhys::quat q{}; q.w = 1.0f; q.x = q.y = q.z = 0.0f;

        // Create capsule as a *dynamic* rigid body
        phys_.addCapsule(eid_u32(eid), radius, height, p, q, 1.0f, 0x0001, 0xFFFF, false);

        if (btRigidBody* rb = FindBodyByEntity(phys_, eid_u32(eid))) {
#if RF_PHYS_SLEEP_ENABLE
            rb->setActivationState(ACTIVE_TAG);        // allow deactivation when idle
            rb->setSleepingThresholds(0.6f, 0.8f);     // linear, angular
            rb->setDeactivationTime(0.3f);
#else
            rb->setActivationState(DISABLE_DEACTIVATION);
#endif
            rb->setAngularFactor(btVector3(0, 0, 1));  // yaw only
            rb->setLinearFactor(btVector3(1, 1, 1));
            rb->setGravity(btVector3(0, 0, -20));
            rb->setDamping(0.05f, 0.10f);
            rb->setFriction(0.8f);
            rb->setRollingFriction(0.0f);
            rb->setSpinningFriction(0.0f);
            rb->setRestitution(0.0f);
            rb->setUserIndex((int)eid_u32(eid));

            int flags = rb->getCollisionFlags();
            flags &= ~btCollisionObject::CF_NO_CONTACT_RESPONSE;
            flags &= ~btCollisionObject::CF_KINEMATIC_OBJECT;
            rb->setCollisionFlags(flags);

#if RF_PHYS_ENABLE_CCD_FOR_CAPSULES
            const btScalar rad = 0.75f;
            rb->setCcdSweptSphereRadius(rad * 0.5f);
            rb->setCcdMotionThreshold(rad * 0.5f);
#endif

            // Ensure Z-up capsule shape
            if (btCollisionShape* cs = rb->getCollisionShape()) {
                if (cs->getShapeType() == CAPSULE_SHAPE_PROXYTYPE) {
                    auto* cap = static_cast<btCapsuleShape*>(cs);
                    const int up = cap->getUpAxis();
                    if (up != 2) {
                        btTransform rot; rot.setIdentity();
                        if (up == 1) { rot.setRotation(btQuaternion(btVector3(1, 0, 0), SIMD_HALF_PI)); }
                        else if (up == 0) { rot.setRotation(btQuaternion(btVector3(0, 1, 0), -SIMD_HALF_PI)); }
                        auto* compound = new btCompoundShape(true);
                        compound->addChildShape(rot, cap);
                        compound->setMargin(0.04f);
                        rb->setCollisionShape(compound);
                        rb->activate(true);
                    }
                }
            }

            // === Force dyn↔dyn collisions enabled on all entities ===
            if (auto* w = phys_.raw()) {
                constexpr short GRP_DYNAMIC = btBroadphaseProxy::DefaultFilter;
                constexpr short MSK_DYNAMIC = btBroadphaseProxy::AllFilter; // collide with statics, default, characters, etc.
                w->removeRigidBody(rb);
                w->addRigidBody(rb, GRP_DYNAMIC, MSK_DYNAMIC);
            }

            SnapCapsuleToGround(phys_.raw(), rb);
        }

        // AOI seed: use current transform (already stored in state)
        if (RF::Transform t0{}; state_.get_transform(eid, t0)) {
            aoi_.on_spawn(eid_u32(eid), t0.px, t0.py);
        }

        input_.erase(eid_u32(eid));
    }

    float ComputeSpawnZ(float x, float y) {
        auto* w = phys_.raw();
        if (!w) return CapsuleCenterOffset();
        float z = CapsuleCenterOffset();
        if (SweepCapsuleDown(w, x, y, z)) return z;
        return CapsuleCenterOffset();
    }

    bool pick_xy_over_terrain(float& outX, float& outY, float& outSearchRadius) {
        if (terrain_bodies_.empty()) return false;

        size_t best = 0; float bestArea = -1.0f;
        for (size_t i = 0; i < terrain_bodies_.size(); ++i) {
            const auto* body = terrain_bodies_[i].body;
            if (!body || !body->getCollisionShape()) continue;
            btVector3 mn, mx; body->getCollisionShape()->getAabb(body->getWorldTransform(), mn, mx);
            const float sx = float(mx.x() - mn.x());
            const float sy = float(mx.y() - mn.y());
            const float area = sx * sy;
            if (area > bestArea) { bestArea = area; best = i; }
        }

        const auto* body = terrain_bodies_[best].body;
        btVector3 mn, mx; body->getCollisionShape()->getAabb(body->getWorldTransform(), mn, mx);
        outX = 0.5f * float(mn.x() + mx.x());
        outY = 0.5f * float(mn.y() + mx.y());
        outSearchRadius = 0.5f * std::min(float(mx.x() - mn.x()), float(mx.y() - mn.y()));
        return true;
    }

    RF::EntityID spawn_player_for(RiftNetTransport::ConnId conn) {
        RF::PlayerCreateParams pp{};
        pp.owner_id = RF::ClientID{ (uint32_t)conn };

        float sx = 0.0f, sy = RFK::TOPDOWN_PLANE_Y, searchR = 50.0f;
        if (!pick_xy_over_terrain(sx, sy, searchR)) { std::cout << "[spawn] WARNING: no terrain bodies; spawning near origin.\n"; }

        auto* w = phys_.raw();
        SpawnPoint sp = FindSafeSpawn(w, sx, sy, /*maxRadius=*/std::max(searchR, 50.0f));
        const float sz = sp.z;

        pp.initial_transform = RF::Transform{ sp.x, sp.y, sz, 0.0f };

        RF::EntityID id = state_.create_player(pp);
        float zProbe = 0.f; bool hit = w && SweepCapsuleDown(w, sx, sy, zProbe);
        std::cout << "[spawnProbe] xy=(" << sx << "," << sy << ") hit=" << (hit ? 1 : 0) << " z=" << zProbe << "\n";

        spawn_physics_for(id, pp.initial_transform);
        owned_[conn] = { id };
        std::cout << "[spawn] conn=" << conn << " -> eid=" << eid_u32(id)
            << " at (" << sp.x << "," << sp.y << "," << sz << ") ok=" << (sp.ok ? 1 : 0) << "\n";
        return id;
    }

    void destroy_entity(RF::EntityID id) {
        aoi_.on_despawn(eid_u32(id));
        phys_.removeBody(eid_u32(id));
        input_.erase(eid_u32(id));
        state_.destroy_entity(id);
        state_.flush_destruction_queue();
        auto it = std::find_if(ids_.begin(), ids_.end(), [&](const RF::EntityID& e) { return eid_u32(e) == eid_u32(id); });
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
                std::cout << "[connect] pre-spawned eid=" << eid_u32(eid) << " for conn=" << c << "\n";
            }
            else {
                const auto c = ev.conn;
                auto it = owned_.find(c);
                if (it != owned_.end()) { for (auto id : it->second) destroy_entity(id); owned_.erase(it); }
                std::cout << "[conn] cleanup entities for conn=" << c << "\n";
            }
        }
    }

    // melee / projectile / riftstep helpers …
    bool test_melee_capsule_sweep(RF::EntityID eid, float range_m = 3.5f) {
        auto* w = phys_.raw(); if (!w) return false;
        btRigidBody* rb = FindBodyByEntity(phys_, eid_u32(eid)); if (!rb) return false;
        constexpr btScalar kRadius = 0.75f, kHalfCyl = 0.75f; btCapsuleShapeZ capsule{ kRadius, 2.0f * kHalfCyl };
        constexpr int pDamage = 25;
        const btTransform& cur = rb->getWorldTransform();
        btTransform from = cur, to = cur;
        RF::Transform t{}; if (!state_.get_transform(eid, t)) return false;
        Shared::Vec3 fwd = { -std::sin(t.yaw), std::cos(t.yaw), 0.0f };
        btVector3 dir(fwd.x, fwd.y, 0.0f);
        to.setOrigin(cur.getOrigin() + dir.normalized() * range_m);
        IgnoreSelfSweep cb(from.getOrigin(), to.getOrigin(), (int)eid_u32(eid));
        w->convexSweepTest(static_cast<const btConvexShape*>(&capsule), from, to, cb);
        if (cb.hasHit()) {
            const btVector3 hit = from.getOrigin().lerp(to.getOrigin(), cb.m_closestHitFraction);
            std::cout << "[melee] HIT eid=" << eid_u32(eid)
                << " frac=" << cb.m_closestHitFraction
                << " at=(" << hit.x() << "," << hit.y() << "," << hit.z() << ")\n";
            if (const btCollisionObject* co = cb.m_hitCollisionObject) {
                const int hitUser = co->getUserIndex();
                if (hitUser != 0 && hitUser != (int)eid_u32(eid)) {
                    RF::EntityID target = eid_from_u32(static_cast<uint32_t>(hitUser));
                    if (state_.apply_damage(target, eid, pDamage)) {
                        RF::StatsComponent s{};
                        if (state_.get_stats(target, s)) {
                            std::cout << "  [proj] dmg=" << pDamage
                                << " -> target " << hitUser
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

    bool test_projectile_raycast(RF::EntityID eid, const Shared::Vec3* aimTargetOpt, float range_m = 12.0f) {
        auto* w = phys_.raw(); if (!w) return false;
        btRigidBody* rb = FindBodyByEntity(phys_, eid_u32(eid)); if (!rb) return false;

		constexpr int kDamage = 15;  // projectiles deal less damage than melee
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

        if (!cb.hasHit()) {
            std::cout << "[proj] MISS eid=" << eid_u32(eid) << "\n";
            return false;
        }

        const btVector3 hit = cb.m_hitPointWorld;
        std::cout << "[proj] HIT eid=" << eid_u32(eid)
            << " at=(" << hit.x() << "," << hit.y() << "," << hit.z() << ")\n";

        // Optional: small physical nudge like you had
        if (btRigidBody* hitRb = btRigidBody::upcast(const_cast<btCollisionObject*>(cb.m_collisionObject))) {
            btVector3 imp = (to - origin).normalized() * 2.0f;
            hitRb->applyCentralImpulse(imp);
            hitRb->activate(true);
        }

        // === Projectile Melee Path ===
        if (const btCollisionObject* co = cb.m_collisionObject) {
            const int hitUser = co->getUserIndex();
            if (hitUser != 0 && hitUser != (int)eid_u32(eid)) {
                RF::EntityID target = eid_from_u32(static_cast<uint32_t>(hitUser));
                if (state_.apply_damage(target, eid, kDamage)) {
                    RF::StatsComponent s{};
                    if (state_.get_stats(target, s)) {
                        std::cout << "  [proj] dmg=" << kDamage
                            << " -> target " << hitUser
                            << " hp=" << s.health << "\n";
                    }
                }
            }
        }

        return true;
    }


    void do_riftstep_physics_and_emit(RiftNetTransport::ConnId conn, RF::EntityID eid, const C2S::RiftStepActivationMsg& m) {
        auto* w = phys_.raw(); if (!w) return;
        btRigidBody* rb = FindBodyByEntity(phys_, eid_u32(eid)); if (!rb) return;
        RF::Transform t{}; if (!state_.get_transform(eid, t)) return;
        auto dir_from_intent = [&](C2S::RiftStepDirectionalIntent di, float yaw)->Shared::Vec3 {
            switch (di) {
            case C2S::RiftStepDirectionalIntent::Intentional_Forward:  return { -std::sinf(yaw),  std::cosf(yaw), 0.0f };
            case C2S::RiftStepDirectionalIntent::Intentional_Backward: return { std::sinf(yaw), -std::cosf(yaw), 0.0f };
            case C2S::RiftStepDirectionalIntent::Intentional_Left:     return { -std::cosf(yaw), -std::sinf(yaw), 0.0f };
            case C2S::RiftStepDirectionalIntent::Intentional_Right:    return { std::cosf(yaw),  std::sinf(yaw), 0.0f };
            default:                                                   return { std::sinf(yaw), -std::cosf(yaw), 0.0f };
            }
            };
        Shared::Vec3 dir{}; bool usedHint = false;
        if ((m.flags & RiftHandler::C2S::RiftStepActivationMsg::RSF_HAS_HINT_TARGET) != 0u) {
            const float lx = m.client_hint_target.x, ly = m.client_hint_target.y; const float l2 = lx * lx + ly * ly;
            if (l2 > 1e-6f) {
                const float invL = 1.0f / std::sqrt(l2); const float sx = lx * invL, fw = ly * invL;
                const float c = std::cos(t.yaw), s = std::sin(t.yaw);
                dir = { c * sx - s * fw,  s * sx + c * fw,  0.0f };
                const float d2 = dir.x * dir.x + dir.y * dir.y; if (d2 > 1e-8f) { const float invD = 1.0f / std::sqrt(d2); dir.x *= invD; dir.y *= invD; }
                usedHint = true;
            }
        }
        if (!usedHint) dir = dir_from_intent(m.directional_intent, t.yaw);
        const float desired = 4.5f, hover = 0.30f;
        const btVector3 start = rb->getWorldTransform().getOrigin();
        const btVector3 d(dir.x, dir.y, dir.z);
        const btVector3 targetXY = start + (d.fuzzyZero() ? btVector3(0, 1, 0) : d.normalized()) * desired;
        constexpr btScalar kRadius = 0.75f, kHalfCyl = 0.75f;
        btCapsuleShapeZ capsule(kRadius, 2.0f * kHalfCyl); capsule.setMargin(btScalar(0.0));
        btTransform tfFrom = rb->getWorldTransform(), tfTo = tfFrom;
        tfFrom.setOrigin(start + btVector3(0, 0, hover)); tfTo.setOrigin(targetXY + btVector3(0, 0, hover));
        IgnoreSelfSweep cb(tfFrom.getOrigin(), tfTo.getOrigin(), (int)eid_u32(eid)); cb.m_collisionFilterMask = 0xFFFF;
        w->convexSweepTest(static_cast<const btConvexShape*>(&capsule), tfFrom, tfTo, cb);
        btVector3 finalPosLifted = tfTo.getOrigin(); if (cb.hasHit()) { const btScalar safeFrac = btScalar(std::max(0.0f, (float)cb.m_closestHitFraction - 0.02f)); finalPosLifted = tfFrom.getOrigin().lerp(tfTo.getOrigin(), safeFrac); }
        btVector3 finalPos(finalPosLifted.x(), finalPosLifted.y(), finalPosLifted.z() - hover);
        {
            btTransform tf = rb->getWorldTransform(); tf.setOrigin(finalPos); rb->setWorldTransform(tf); rb->setInterpolationWorldTransform(tf);
            const btScalar vz = rb->getLinearVelocity().getZ(); rb->setLinearVelocity(btVector3(0, 0, vz)); rb->activate(true); SnapCapsuleToGround(w, rb);
            const btTransform& tfOut = rb->getWorldTransform(); t.px = (float)tfOut.getOrigin().x(); t.py = (float)tfOut.getOrigin().y(); t.pz = (float)tfOut.getOrigin().z(); state_.set_transform(eid, t);
        }
        S2C::S2C_RiftStep out{}; out.server_tick = static_cast<uint32_t>(current_tick_); out.instigator_entity_id = eid_u32(eid);
        out.actual_start_position = MetersToQPos3((float)start.x(), (float)start.y(), (float)start.z());
        out.calculated_target_position = MetersToQPos3((float)targetXY.x(), (float)targetXY.y(), (float)targetXY.z());
        out.actual_final_position = MetersToQPos3(t.px, t.py, t.pz);
        out.cosmetic_travel_ms = 125; out.vfx_start_tag = out.vfx_travel_tag = out.vfx_end_tag = 0;
        out.entry_effects.clear(); out.exit_effects.clear();
        std::vector<uint8_t> bytes; RiftHandler::Pack(bytes, out); net_.send_to(conn, bytes.data(), (uint32_t)bytes.size());
        std::cout << "[rift] eid=" << eid_u32(eid) << " from=(" << (float)start.x() << "," << (float)start.y() << "," << (float)start.z() << ")"
            << " to=(" << t.px << "," << t.py << "," << t.pz << ")\n";
    }

    void print_window_stats(uint64_t tick) {
        auto pct = [&](Perf::BudgetMeter& m)->std::pair<double, double> { return { m.pct_ms(0.95), m.pct_ms(0.99) }; };
        auto [p95_pump, p99_pump] = pct(budgets_.pump);
        auto [p95_disp, p99_disp] = pct(budgets_.dispatch);
        auto [p95_phys, p99_phys] = pct(budgets_.phys);
        auto [p95_snap, p99_snap] = pct(budgets_.snap);
        auto [p95_send, p99_send] = pct(budgets_.send);

        std::cout << "tick=" << tick << " last_frame_bytes=" << frame_.size() << "\n";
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
        int   res = resEnv ? std::max(2, atoi(resEnv)) : 4096;
        float mps = mpsEnv ? (float)atof(mpsEnv) : 1.0f;
        std::string pattern = patEnv ? patEnv : "hm_{x}_{y}";
        float hrng = rngEnv ? (float)atof(rngEnv) : 300.0f;
        float hoff = hofEnv ? (float)atof(hofEnv) : 0.0f;
        bool  pref = prfEnv ? (atoi(prfEnv) != 0) : true;
        terrain_.Init(root, mps, res, pattern + ".png", "hm_{x}_{y}.raw", pref, hrng, hoff, 1337ull);

        std::vector<TerrainTileKey> keys = TerrainScan::FindTilesInDir(root, pattern);
        if (keys.empty()) keys.push_back({ 0,0 });

        auto* w = phys_.raw(); if (!w) return false;
        int loaded = 0; terrain_bodies_.clear();
        for (const auto& k : keys) {
            const TerrainTile& tile = terrain_.GetOrBuild(k);
            if (tile.heights.empty()) continue;
            TerrainBulletObjects objs = terrain_.AddToBulletWorld(tile, w, /*upAxis*/2, /*friction*/0.9f);
            if (objs.body) { terrain_bodies_.push_back(objs); ++loaded; }
        }
        std::cout << "[terrain] loaded tiles=" << loaded << " root='" << root << "' res=" << res << " mps=" << mps << "\n";
        if (loaded <= 0) return false;

        btVector3 mn(+BT_LARGE_FLOAT, +BT_LARGE_FLOAT, +BT_LARGE_FLOAT);
        btVector3 mx(-BT_LARGE_FLOAT, -BT_LARGE_FLOAT, -BT_LARGE_FLOAT);
        for (const auto& tb : terrain_bodies_) {
            const btCollisionObject* b = tb.body; if (!b || !b->getCollisionShape()) continue;
            btVector3 tmn, tmx; b->getCollisionShape()->getAabb(b->getWorldTransform(), tmn, tmx);
            mn.setMin(tmn); mx.setMax(tmx);
        }
        btVector3 center = 0.5f * (mn + mx);
        if (std::fabs(center.x()) > 1e4f || std::fabs(center.y()) > 1e4f) {
            terrain_bias_ = btVector3(-center.x(), -center.y(), 0.0f);
            for (auto& tb : terrain_bodies_) {
                btRigidBody* body = tb.body; if (!body) continue;
                btTransform tf = body->getWorldTransform();
                tf.setOrigin(tf.getOrigin() + terrain_bias_);
                body->setWorldTransform(tf);
                if (btMotionState* ms = body->getMotionState()) ms->setWorldTransform(tf);
                w->updateSingleAabb(body);
            }
            enforce_terrain_filters();
            std::cout << "[terrain] recentered XY by (" << terrain_bias_.x() << ", " << terrain_bias_.y() << "), world now near origin.\n";
        }
        else {
            terrain_bias_.setValue(0, 0, 0);
        }
        return true;
    }

    void enforce_terrain_filters() {
        auto* w = phys_.raw(); if (!w) return;
        for (auto& tb : terrain_bodies_) {
            btCollisionObject* obj = tb.body; if (!obj) continue;
            int flags = obj->getCollisionFlags();
            flags |= btCollisionObject::CF_STATIC_OBJECT;
            flags &= ~btCollisionObject::CF_KINEMATIC_OBJECT;
            flags &= ~btCollisionObject::CF_NO_CONTACT_RESPONSE;
            obj->setCollisionFlags(flags);
            if (btCollisionShape* sh = obj->getCollisionShape()) { sh->setMargin(0.0f); }
            const short group = btBroadphaseProxy::StaticFilter;
            const short mask = btBroadphaseProxy::AllFilter;
            if (btRigidBody* rb = btRigidBody::upcast(obj)) { w->removeRigidBody(rb); w->addRigidBody(rb, group, mask); }
            else { w->removeCollisionObject(obj); w->addCollisionObject(obj, group, mask); }
            w->updateSingleAabb(obj);
        }
        if (!terrain_bodies_.empty()) {
            btCollisionObject* o = terrain_bodies_.front().body; auto* h = o ? o->getBroadphaseHandle() : nullptr;
            std::cout << "[terrain-filters] flags=" << (o ? o->getCollisionFlags() : -1)
                << " group=" << (h ? h->m_collisionFilterGroup : -1)
                << " mask=" << (h ? h->m_collisionFilterMask : -1) << "\n";
        }
    }

private:
    // clock + state + snapshot + net
    RFT::RtClock clock_{};
    RF::RiftState state_{};
    std::vector<uint8_t> frame_{};
    RiftNetTransport net_{};

    // physics world
    RFPhys::World phys_{};
    // Terrain service + Bullet bodies for lifetime mgmt
    TerrainService terrain_{};
    std::vector<TerrainBulletObjects> terrain_bodies_{};
    btVector3 terrain_bias_{ 0,0,0 };
    // abilities
    std::unique_ptr<RiftAbilities::Module> abilities_{};
    std::unique_ptr<ServerAbilitiesBus>    abilities_bus_{};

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
