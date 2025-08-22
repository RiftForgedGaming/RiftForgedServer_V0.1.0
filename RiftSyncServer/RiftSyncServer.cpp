// RiftSyncServer_v4_connstable.cpp — RF::RiftState + pure RWire I/O (stable ConnId, Z-up)
// Build: VS2022 (/std:c++20). Single TU, no PCH.

#define NOMINMAX
#define _CRT_SECURE_NO_WARNINGS

// ===================== toggles =====================
#define DEV_SINGLE_CLIENT_FALLBACK 1   // if raw client handles wobble, attribute packets to the only live conn
#define LOG_UNKNOWN_RAW_ONCE       1   // log a one-time notice when fallback is used
#define DISABLE_SELF_CHECK         1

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

// 6) Our S2C header+body pack shim (this answer)
#include "src/core/serialization/server_s2c_pack_shims.hpp"

// 6.5)
#include "src/core/serialization/rfh_pack_bridge.hpp"

// 7) Finally, the dispatcher
#include "include/net/Wire_Dispatch_Server.hpp"



// === Rift core ===
#include "RiftTime.hpp"
#include "RiftState.hpp"                        // RF::RiftState API
#include "include/RiftHandler/rfh_public.hpp"   // EntityView + encode_s2c_snapshot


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

// === RiftPhys ===
#include "RiftPhys/IRiftPhysics.hpp"
#ifdef RIFTPHYS_CAN_PULL_POSES
#include "RiftPhys/StateSync.hpp"
#endif
namespace RiftPhys { std::unique_ptr<RiftPhys::IRiftPhysics> CreateRiftPhysics(bool topDown); }

// Short aliases
namespace RH = ::RiftHandler;
namespace C2S = ::RiftHandler::C2S;
namespace S2C = ::RiftHandler::S2C;
namespace Shared = ::RiftHandler::Shared;
namespace RWire = ::RiftHandler::Wire;

 //Minimal forward decls for RWire helpers implemented in rfh_wire_endian_and_serializers.cpp
//namespace RiftHandler {
//    namespace Wire {
//        enum class Kind : uint16_t;
//        void PackHeader(std::vector<uint8_t>& out, Kind kind, uint32_t payloadLen, uint16_t version);
//        void Pack(std::vector<uint8_t>& out, const ::RiftHandler::S2C::S2C_RiftStepInitiatedMsg&);
//        void Pack(std::vector<uint8_t>& out, const ::RiftHandler::S2C::S2C_BasicAttackFailedMsg&);
//        void Pack(std::vector<uint8_t>& out, const ::RiftHandler::S2C::S2C_AbilityFailedMsg&);
//        void Pack(std::vector<uint8_t>& out, const ::RiftHandler::S2C::S2C_PongMsg&);
//        void Pack(std::vector<uint8_t>& out, const ::RiftHandler::S2C::S2C_JoinSuccessMsg&);
//    }
//}

// ===================== Config =====================
namespace RFK {
    static constexpr uint32_t DT_US = 5000;       // 200 Hz
    static constexpr uint32_t ENTS = 0;           // monsters to pre-spawn (demo)
    static constexpr uint32_t LOG_WINDOW_TICKS = 200;

    static constexpr size_t   SNAP_RESERVE_BYTES = 8192;

    static constexpr float    TOPDOWN_PLANE_Y = 0.f; // Z-up → Y is ground forward/back
    static constexpr float    INPUT_SPEED = 4.0f;
    static constexpr uint16_t LISTEN_PORT = 8888;

    static constexpr bool     DEMO_AUTOPILOT = false; // leave false for WASD tests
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
namespace RF { struct EntityID; }
static inline uint32_t eid_u32(RF::EntityID id) noexcept { return id.v; }

// ===================== Physics bridge =====================
class PhysBridge {
public:
    explicit PhysBridge(bool /*zUp*/) {}

    void init_world() {
        phys_ = RiftPhys::CreateRiftPhysics(false);
        if (phys_) phys_->init();
        if (!phys_) return;
        RiftPhys::ShapeDesc ground{};
        ground.kind = RiftPhys::ShapeKind::Box; ground.x = 200.f; ground.y = 200.f; ground.z = 0.25f;
        phys_->create_static(ground, { 0.f, 0.f, -ground.z, 0.f });
    }

    void on_spawn(RF::EntityID eid, const RF::Transform& t) {
        if (!phys_) return;
        const uint32_t key = eid_u32(eid);
        float o[3] = { t.px, t.py, 500.0f }; float d[3] = { 0.0f, 0.0f, -1.0f };
        RiftPhys::RayHit hit{}; float z = 1.0f;
        if (phys_->raycast(o, d, 2000.0f, hit)) z = hit.pz + 0.5f;
        RiftPhys::RigidBodyDesc rb{}; rb.dynamic = true; rb.mass = 1.f; rb.ccd = true; rb.kinematic = false; rb.shape.kind = RiftPhys::ShapeKind::Sphere; rb.shape.x = 0.5f;
        RiftPhys::Pose p{ t.px, t.py, z, t.yaw };
        const uint32_t pid = phys_->create_body(rb, p);
        eid2pid_[key] = pid;
        input_.erase(key);
    }

    void on_destroy(RF::EntityID eid) {
        if (!phys_) return;
        const uint32_t key = eid_u32(eid);
        auto it = eid2pid_.find(key);
        if (it == eid2pid_.end()) return;
        phys_->destroy(it->second); eid2pid_.erase(it); input_.erase(key);
    }

    void apply_input(RF::EntityID eid, float strafe, float forward, float yawRate) {
        const uint32_t key = eid_u32(eid);
        auto& st = input_[key];
        st.strafe = std::clamp(strafe, -1.f, 1.f);
        st.forward = std::clamp(forward, -1.f, 1.f);
        st.yawRate = yawRate;
        st.inactive_s = 0.0f;
    }

    void step(float dt_s, RF::RiftState& state) {
        if (!phys_) return;

        for (auto& kv : input_) kv.second.inactive_s += dt_s;
        constexpr float INPUT_TIMEOUT_S = 0.100f;

        // drive by last-seen inputs
        for (const auto& kv : eid2pid_) {
            const uint32_t key = kv.first;

            RF::EntityID eid{}; bool have = false;
            state.for_each_entity([&](RF::EntityID e) { if (eid_u32(e) == key) { eid = e; have = true; }});
            if (!have) continue;

            RF::Transform t{}; if (!state.get_transform(eid, t)) continue;

            float strafe = 0.f, forward = 0.f, yawRate = 0.f;
            if (auto itIn = input_.find(key); itIn != input_.end() && itIn->second.inactive_s < INPUT_TIMEOUT_S) {
                strafe = itIn->second.strafe;
                forward = itIn->second.forward;
                yawRate = itIn->second.yawRate;
            }

            // Z-up: local (strafe,forward) → world XY with yaw
            const float c = std::cos(t.yaw), s = std::sin(t.yaw);
            const float vx = (c * strafe - s * forward) * RFK::INPUT_SPEED;
            const float vy = (s * strafe + c * forward) * RFK::INPUT_SPEED;
            phys_->set_velocity(kv.second, vx, vy, 0.f);

            t.yaw += yawRate * 1.8f * dt_s;
            if (t.yaw > 3.14159265f) t.yaw -= 6.28318531f;
            if (t.yaw < -3.14159265f) t.yaw += 6.28318531f;
            state.set_transform(eid, t);
        }

        phys_->step(dt_s);

        // pull poses back
        for (const auto& kv : eid2pid_) {
            const uint32_t key = kv.first;
            RF::EntityID eid{}; bool have = false;
            state.for_each_entity([&](RF::EntityID e) { if (eid_u32(e) == key) { eid = e; have = true; }});
            if (!have) continue;

            RiftPhys::Pose p{}; if (!phys_->get_pose(kv.second, p)) continue;
            RF::Transform t{}; if (!state.get_transform(eid, t)) continue;
            t.px = p.px; t.py = p.py; t.pz = p.pz;
            state.set_transform(eid, t);
        }
    }

private:
    struct InputState { float strafe{ 0 }, forward{ 0 }, yawRate{ 0 }; float inactive_s{ 999.f }; };
    std::unique_ptr<RiftPhys::IRiftPhysics> phys_{};
    std::unordered_map<uint32_t, uint32_t> eid2pid_;
    std::unordered_map<uint32_t, InputState> input_;
};

// ===================== RiftNet transport (stable ConnId) =====================
class RiftNetTransport {
public:
    using ConnId = uint32_t;

    RiftNetTransport() = default;
    ~RiftNetTransport() { if (server_) { rift_server_stop(server_); rift_server_destroy(server_); } }

    bool init(uint16_t listen_port) {
        const char* bind_addrs[] = { "0.0.0.0", "127.0.0.1" };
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
        ConnId        conn;       // stable small integer (0 = invalid)
        bool          resolved;   // true if mapped directly from raw; false if fallback used
        std::vector<uint8_t> bytes;
    };

    struct ConnEvent { enum Type { Connect, Disconnect } type; ConnId conn; };

    void drain_packets(std::vector<Packet>& out) { std::lock_guard<std::mutex> lk(inbox_mtx_); out.swap(inbox_); }
    void drain_conn_events(std::vector<ConnEvent>& out) { std::lock_guard<std::mutex> lk(conn_mtx_); out.swap(conn_events_); }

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
        // If only one active conn exists, attribute packets to it.
        if (conns_active_.size() == 1) {
            resolved = false;
            return *conns_active_.begin();
        }
#endif
        resolved = false;
        return 0; // invalid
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
            // ❌ was: stable_from_raw(ev->data.client_id, resolved);
            ConnId cid = stable_from_raw(ev->data.packet.sender_id, resolved);

#if DEV_SINGLE_CLIENT_FALLBACK && LOG_UNKNOWN_RAW_ONCE
            if (!resolved && cid && !warned_fallback_) {
                warned_fallback_ = true;
                std::cout << "[warn] raw client handle unmapped; attributing packets to the only live connection (dev fallback).\n";
            }
#endif

            if (!cid) {
                // If we can’t resolve this raw id and there are multiple conns, drop cleanly.
                // (Optional: add a once-per-raw warning here)
                return;
            }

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
        EntityView v{}; v.id = eid_u32(id); v.px = t.px; v.py = t.py; v.pz = t.pz; v.yaw = t.yaw; v.anim_state = 0;
        views.push_back(v);
        });
    std::sort(views.begin(), views.end(), [](const EntityView& a, const EntityView& b) { return a.id < b.id; });

    RiftHandler::S2C_Snapshot_Header hdr{ 0u, 0u, (uint16_t)views.size() };
    std::vector<uint8_t> payload(18u + (uint32_t)views.size() * 22u);
    uint32_t pay_len = 0;
    auto st = RiftHandler::encode_s2c_snapshot(hdr, views.data(), (uint16_t)views.size(),
        payload.data(), (uint32_t)payload.size(), &pay_len);
    if (st != RiftHandler::Status::OK) return false;

    out_frame.clear(); out_frame.reserve(12 + pay_len);
    // Use the 3-field header writer (Header{kind,version,length})
    RWire::Header hh{
        static_cast<uint16_t>(RWire::Kind::S2C_Snapshot),
        RWire::kVersion,
        static_cast<uint32_t>(pay_len)
    };
    out_frame.clear();
    out_frame.reserve(8 + pay_len);        // 3-field header is 8 bytes
    RWire::PackHeader(out_frame, hh);
    out_frame.insert(out_frame.end(), payload.data(), payload.data() + pay_len);

    if (stats) stats->frame_bytes = (uint32_t)out_frame.size();
    return true;
}

// ===================== Server =====================
class RiftSyncServer : public RiftServerDispatch::IHandlers {
public:
    RiftSyncServer() : physics_(std::make_unique<PhysBridge>(true)) {}

    bool init(uint32_t dt_us, uint64_t start_tick) {
        clock_.init(dt_us, start_tick);
        frame_.reserve(RFK::SNAP_RESERVE_BYTES);
        physics_->init_world();
#if RFS_HAS_SELF_CHECK
        selfcheck_.reset();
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
            physics_->on_spawn(id, mp.initial_transform);
        }
        std::cout << "Spawned " << n << " entities\n";
    }

    void tick_once() {
        using Perf::ScopeTimer;
        const uint64_t t = clock_.tick();
        const float dt_s = float(clock_.dt_us()) / 1'000'000.0f;

        handle_conn_events();

        // Drain & dispatch
        {
            ScopeTimer TT;
            std::vector<RiftNetTransport::Packet> packets; net_.drain_packets(packets);
            for (auto& p : packets) {
                if (p.conn == 0) { /* no mapping, ignore */ continue; }
                current_conn_ = p.conn;
                (void)RiftServerDispatch::DispatchC2S(p.bytes.data(), (uint32_t)p.bytes.size(), *this);
            }
            budgets_.pump.sample(TT.elapsed_ns());
        }

        if constexpr (RFK::DEMO_AUTOPILOT) {
            if (!ids_.empty()) {
                const float ang = float(t % (RFK::LOG_WINDOW_TICKS * 10)) * 0.01f;
                physics_->apply_input(ids_[0], 0.75f * std::cos(ang), 0.75f * std::sin(ang), 0.0f);
            }
        }

        { ScopeTimer TT; physics_->step(dt_s, state_); budgets_.phys.sample(TT.elapsed_ns()); }

        // Build + send snapshot
        SnapshotStatsLite stats{};
        { ScopeTimer TT; (void)build_full_snapshot_frame(state_, t, last_snapshot_tick_, frame_, &stats); budgets_.snap.sample(TT.elapsed_ns()); }
        cnt_.snapshot_bytes += stats.frame_bytes;
        { ScopeTimer TT; net_.send_snapshot(frame_); budgets_.send.sample(TT.elapsed_ns()); }
        last_snapshot_tick_ = t;

#if RFS_HAS_SELF_CHECK
        if (!ids_.empty()) selfcheck_.on_frame(frame_, 0 /*hash TBD*/);
#endif

        if ((t > 0) && (t % RFK::LOG_WINDOW_TICKS) == 0ull) {
            budgets_.end_window_apply();
            print_window_stats(t, stats);
            reset_window_counters(t);
            budgets_.begin_window(RFK::LOG_WINDOW_TICKS);
        }
        clock_.step();
    }

    void shutdown() {/* no-op */ }

private: // ====== C2S Handlers ======
    void On(const C2S::MovementInputMsg& m) override {
        // Z-up: forward on local +Y
        const float strafe = m.local_direction_intent.x;
        const float forward = m.local_direction_intent.y;

        auto it = owned_.find(current_conn_);
        if (it == owned_.end() || it->second.empty()) {
            std::cout << "  (warn: client has no owned entities) conn=" << current_conn_ << "\n";
            return;
        }
        const RF::EntityID eid = it->second.front();
        physics_->apply_input(eid, strafe, forward, 0.0f);
    }

    void On(const C2S::TurnIntentMsg& m) override {
        const float delta_deg = m.turn_delta_degrees;
        const float dt_s = float(clock_.dt_us()) / 1'000'000.0f;
        const float yawRate = (delta_deg * 3.14159265f / 180.0f) / dt_s;

        auto it = owned_.find(current_conn_);
        if (it == owned_.end() || it->second.empty()) return;

        const RF::EntityID eid = it->second.front();
        physics_->apply_input(eid, 0.0f, 0.0f, yawRate);
    }

    void On(const C2S::RiftStepActivationMsg& m) override {
        const RF::EntityID inst = it_or_first_owned(current_conn_);
        S2C::S2C_RiftStepInitiatedMsg out{};
        out.instigator_entity_id = eid_u32(inst);
        const auto pos = state_pos(inst);
        out.actual_start_position = pos;
        out.calculated_target_position = m.target_position;
        out.actual_final_position = m.target_position;
        out.cosmetic_travel_duration_sec = 0.2f;
        out.start_vfx_id = "rift_start";
        out.travel_vfx_id = "rift_travel";
        out.end_vfx_id = "rift_end";
        out.entry_effect_ids = {};
        out.exit_effect_ids = {};
        std::vector<uint8_t> bytes; RiftHandler::Pack(bytes, out);
        net_.send_to(current_conn_, bytes.data(), (uint32_t)bytes.size());
    }

    void On(const C2S::BasicAttackIntentMsg& m) override {
        if (m.source_entity_id == m.target_entity_id) {
            S2C::S2C_BasicAttackFailedMsg out{ m.source_entity_id, S2C::BasicAttackFailureReason::INVALID_TARGET };
            std::vector<uint8_t> bytes; RiftHandler::Pack(bytes, out);
            net_.send_to(current_conn_, bytes.data(), (uint32_t)bytes.size());
        }
    }

    void On(const C2S::UseAbilityMsg& m) override {
        S2C::S2C_AbilityFailedMsg out{ eid_u32(it_or_first_owned(current_conn_)), m.ability_id, S2C::AbilityFailureReason::NOT_ENOUGH_RESOURCES };
        std::vector<uint8_t> bytes; RiftHandler::Pack(bytes, out);
        net_.send_to(current_conn_, bytes.data(), (uint32_t)bytes.size());
    }

    void On(const C2S::InteractMsg& m) override {
		S2C::S2C_NPCInteractMessage out{};
    }

    void On(const C2S::PingMsg& m) override {
        S2C::S2C_PongMsg pong{ m.client_timestamp_ms, m.client_timestamp_ms };
        std::vector<uint8_t> bytes; RiftHandler::Pack(bytes, pong);
        net_.send_to(current_conn_, bytes.data(), (uint32_t)bytes.size());
    }

    void On(const C2S::JoinRequestMsg& m) override {
        // one-player-per-client policy
        auto& vec = owned_[current_conn_];
        if (vec.empty()) {
            (void)spawn_player_for(current_conn_);
        }
        const auto first = it_or_first_owned(current_conn_);
        const uint32_t player_id = eid_u32(first);

        S2C::S2C_JoinSuccessMsg ok{
            player_id,
            (uint16_t)(1'000'000 / RFK::DT_US),
            std::string("welcome, ") + std::string(m.username, m.username + 32)
        };
        std::vector<uint8_t> bytes; RiftHandler::Pack(bytes, ok);
        net_.send_to(current_conn_, bytes.data(), (uint32_t)bytes.size());
        std::cout << "[join] conn=" << current_conn_ << " -> eid=" << player_id
            << " user='" << std::string(m.username, m.username + 32) << "'\n";
    }

private: // ====== helpers ======
    RF::EntityID it_or_first_owned(RiftNetTransport::ConnId conn) const {
        auto it = owned_.find(conn);
        if (it == owned_.end() || it->second.empty()) return RF::EntityID{};
        return it->second[0];
    }

    Shared::Vec3 state_pos(RF::EntityID eid) const {
        RF::Transform t{}; if (state_.get_transform(eid, t)) return { t.px, t.py, t.pz };
        return { 0,0,0 };
    }

    RF::EntityID spawn_player_for(RiftNetTransport::ConnId conn) {
        RF::PlayerCreateParams pp{};
        pp.owner_id = RF::ClientID{ (uint32_t)conn }; // stable small ID ties to conn
        pp.initial_transform = RF::Transform{ 0.0f, RFK::TOPDOWN_PLANE_Y, 0.0f, 0.0f };

        RF::EntityID id = state_.create_player(pp);
        // debug: print entity list once
        size_t n = 0;
        std::cout << "[dbg] entities now: ";
        state_.for_each_entity([&](RF::EntityID e) { ++n; std::cout << eid_u32(e) << " "; });
        std::cout << "(count=" << n << ")\n";

        // sanity check for duplicate EIDs
        bool dup = false;
        state_.for_each_entity([&](RF::EntityID e) { if (eid_u32(e) == eid_u32(id) && e.v != id.v) dup = true; });
        if (dup) { std::cerr << "[FATAL] Duplicate EID assigned: " << eid_u32(id) << "\n"; }

        physics_->on_spawn(id, pp.initial_transform);

        auto& vec = owned_[conn];
        vec.clear();
        vec.push_back(id);

        std::cout << "[spawn] conn=" << conn << " -> eid=" << eid_u32(id) << "\n";
        return id;
    }

    void destroy_entity(RF::EntityID id) {
        physics_->on_destroy(id);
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

                // send a JoinSuccess immediately so inputs have an owner even if JOIN is late
                S2C::S2C_JoinSuccessMsg ok{
                    eid_u32(eid),
                    (uint16_t)(1'000'000 / RFK::DT_US),
                    "auto-spawn"
                };
                std::vector<uint8_t> bytes; RiftHandler::Pack(bytes, ok);
                net_.send_to(c, bytes.data(), (uint32_t)bytes.size());

                std::cout << "[connect] pre-spawned eid=" << eid_u32(eid)
                    << " for conn=" << c << "\n";
            }
            else { // Disconnect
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
    // clock + state + snapshot + net
    RFT::RtClock clock_{};
    RF::RiftState state_{};
    std::vector<uint8_t> frame_{};
    RiftNetTransport net_{};
    std::unique_ptr<PhysBridge> physics_{};

    RiftNetTransport::ConnId current_conn_{ 0 };
    uint64_t last_snapshot_tick_{ 0 };

    std::vector<RF::EntityID> ids_{};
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
    std::cout << "--- RiftSyncServer v4 (RF::RiftState + Wire, stable ConnId) ---\n";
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
        server.shutdown();
        std::cout << "Server shut down cleanly.\n";
        return 0;
    }
    catch (const std::exception& e) { std::cerr << "Fatal exception: " << e.what() << "\n"; }
    catch (...) { std::cerr << "Fatal exception: unknown\n"; }
    return 99;
}
