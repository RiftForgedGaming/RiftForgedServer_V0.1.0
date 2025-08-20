// RiftSyncServer.cpp — RiftNet C-API server using RiftPhys (Bullet under the hood)
// Build: VS2022 (/std:c++20). No PCH in this TU.

#define NOMINMAX
#define _CRT_SECURE_NO_WARNINGS
#define RIFT_DELTA_SNAPSHOTS 1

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

// === Rift core ===
#include "RiftTime.hpp"
#include "RiftEventBus.hpp"
#include "RiftState.hpp"
#include "rfh_public.hpp"


// === Snapshots ===
#if RIFT_DELTA_SNAPSHOTS
#include "include/RiftDeltaSnapshot/RiftDeltaSnapshot.hpp"
using SnapshotBuilderT = RFSnap::DeltaSnapshotBuilder;
#else
#include "include/RiftSnapshot/RiftSnapshot.hpp"
using SnapshotBuilderT = RFSnap::SnapshotBuilder;
#endif

#include  "src/core/Server/RiftSelfCheck/RiftSelfCheck.hpp"
// Optional self-check
#if __has_include("RiftSelfCheck.hpp")
#include "RiftSelfCheck.hpp"
#define RFS_HAS_SELF_CHECK 1
#else
#define RFS_HAS_SELF_CHECK 0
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

using namespace RFT;
using namespace RFB;
using namespace RFS;
using namespace RFSnap;
using namespace RFH;
using RiftNet::Logging::Logger;

namespace RiftPhys { std::unique_ptr<IRiftPhysics> CreateRiftPhysics(bool topDown); }

// ---- Optional feature hooks (leave 0 if unavailable) ----
#ifndef RFSNAP_HAS_LOW_LATENCY_SWITCH
#define RFSNAP_HAS_LOW_LATENCY_SWITCH 0
#endif
#ifndef RFS_STATE_HAS_INTEREST_BUDGET_SWITCH
#define RFS_STATE_HAS_INTEREST_BUDGET_SWITCH 0
#endif
static constexpr uint32_t CTRL_MAGIC = 0x4354524Cu;
struct CtrlAssign { uint32_t magic; uint32_t eid; };
// =========================== KNOBS ===========================
namespace RFK {
    static constexpr uint32_t DT_US = 5000;       // 200 Hz
    static constexpr uint32_t ENTS = 0;
    static constexpr uint32_t LOG_WINDOW_TICKS = 120;

    static constexpr uint32_t BUS_CAPACITY = 200'000;
    static constexpr size_t   SNAP_RESERVE_BYTES = 8192;

    static constexpr double BASELINE_SECS = 1.0;
    static constexpr float  EPS_POS = 1e-3f;
    static constexpr float  EPS_YAW = 1e-3f;

    static constexpr uint16_t LISTEN_PORT = 8888;

    static constexpr bool DEMO_AUTOPILOT = false;

    static constexpr float TOPDOWN_PLANE_Y = 0.f;
    static constexpr float INPUT_SPEED = 4.0f;
}
// ============================================================

static constexpr uint16_t EVT_INPUT = 1;
static constexpr uint16_t PROD_HANDLER = 10;

#pragma pack(push, 1)
struct EvInput { uint32_t id; float mx, my; float ax, ay; uint32_t buttons; };
#pragma pack(pop)
static_assert(sizeof(EvInput) == 24, "EvInput must be 24 bytes on wire");

// ===================== Perf/Budget =====================
namespace Perf {
    using steady = std::chrono::steady_clock;
    static inline steady::time_point now() { return steady::now(); }
    static inline uint64_t ns(steady::duration d) { return std::chrono::duration_cast<std::chrono::nanoseconds>(d).count(); }

    struct ScopeTimer {
        steady::time_point t0{ now() };
        uint64_t elapsed_ns() const { return ns(steady::now() - t0); }
    };

    struct BudgetMeter {
        const char* name;
        uint64_t ns_budget;
        int tripN;
        int overN{ 0 };
        bool tripped{ false };
        uint64_t acc_ns{ 0 };
        std::vector<uint32_t> samples_ns; // per-window

        void begin_window(size_t expect) { samples_ns.clear(); samples_ns.reserve(expect); acc_ns = 0; overN = 0; tripped = false; }
        void sample(uint64_t ns) {
            acc_ns += ns;
            samples_ns.push_back((uint32_t)std::min<uint64_t>(ns, UINT32_MAX));
            if (ns > ns_budget) { if (++overN >= tripN) { tripped = true; overN = 0; } }
        }
        double avg_ms() const {
            const size_t n = samples_ns.size();
            return n ? (double(acc_ns) / 1e6) / double(n) : 0.0;
        }
        double pct_ms(double p) const {
            if (samples_ns.empty()) return 0.0;
            std::vector<uint32_t> tmp = samples_ns;
            const size_t k = (size_t)std::clamp(std::ceil(p * (tmp.size() - 1)), 0.0, double(tmp.size() - 1));
            std::nth_element(tmp.begin(), tmp.begin() + k, tmp.end());
            return double(tmp[k]) / 1e6;
        }
    };

    struct Budgets {
        BudgetMeter pump{ "pump",      300'000,  8 };
        BudgetMeter merge{ "merge",     200'000,  8 };
        BudgetMeter dispatch{ "dispatch",  600'000,  8 };
        BudgetMeter phys{ "phys",    1'200'000,  8 };
        BudgetMeter snap{ "snapshot",  700'000,  8 };
        BudgetMeter send{ "send",      400'000,  8 };

        bool degrade_compression{ false };
        bool degrade_interest{ false };

        void begin_window(size_t expect_per_meter) {
            pump.begin_window(expect_per_meter);
            merge.begin_window(expect_per_meter);
            dispatch.begin_window(expect_per_meter);
            phys.begin_window(expect_per_meter);
            snap.begin_window(expect_per_meter);
            send.begin_window(expect_per_meter);
            degrade_compression = false;
            degrade_interest = false;
        }
        void end_window_apply() {
            degrade_compression = degrade_compression || snap.tripped || send.tripped;
            degrade_interest = degrade_interest || phys.tripped || dispatch.tripped;
        }
    };
} // namespace Perf

// ===================== RiftPhys bridge =====================
class PhysBridge {
public:
    explicit PhysBridge(bool zUp) : zUp_(zUp) {}

    void init_world() {
        phys_ = RiftPhys::CreateRiftPhysics(false);
        if (phys_) phys_->init();
        if (!phys_) return;

        // Fallback plane
        RiftPhys::ShapeDesc ground{}; ground.kind = RiftPhys::ShapeKind::Box;
        ground.x = 200.f; ground.y = 200.f; ground.z = 0.25f;
        phys_->create_static(ground, { 0.f, 0.f, -ground.z, 0.f });
    }

    void on_spawn(uint32_t id, const RFS::Transform& t) {
        if (!phys_) return;
        float o[3] = { t.px, t.py, 500.0f };
        float d[3] = { 0.0f, 0.0f, -1.0f };
        RiftPhys::RayHit hit{};
        float z = 1.0f;
        if (phys_->raycast(o, d, 2000.0f, hit)) z = hit.pz + 0.5f;

        RiftPhys::RigidBodyDesc rb{};
        rb.dynamic = true; rb.mass = 1.f; rb.ccd = true; rb.kinematic = false;
        rb.shape.kind = RiftPhys::ShapeKind::Sphere; rb.shape.x = 0.5f;
        RiftPhys::Pose p{ t.px, t.py, z, t.yaw };
        uint32_t pid = phys_->create_body(rb, p);
        eid2pid_[id] = pid;
    }

    void on_destroy(uint32_t id) {
        if (!phys_) return;
        auto it = eid2pid_.find(id); if (it == eid2pid_.end()) return;
        phys_->destroy(it->second); eid2pid_.erase(it);
        input_.erase(id);
    }

    void apply_input(uint32_t id, float strafe, float forward, float yawRate) {
        auto& st = input_[id];
        st.strafe = strafe; st.forward = forward; st.yawRate = yawRate; st.touched = true;
    }

    void step(float dt_s, RFS::State& state) {
        if (!phys_) return;

        for (const auto& kv : eid2pid_) {
            const uint32_t eid = kv.first;
            RFS::Transform t{}; RFS::Anim a{};
            if (!state.try_get(eid, &t, &a)) continue;

            const auto itIn = input_.find(eid);
            const float strafe = (itIn != input_.end() && itIn->second.touched) ? itIn->second.strafe : 0.f;
            const float forward = (itIn != input_.end() && itIn->second.touched) ? itIn->second.forward : 0.f;
            const float yawRate = (itIn != input_.end() && itIn->second.touched) ? itIn->second.yawRate : 0.f;

            const float c = std::cos(t.yaw), s = std::sin(t.yaw);
            const float vx = (c * forward - s * strafe) * RFK::INPUT_SPEED;
            const float vy = (s * forward + c * strafe) * RFK::INPUT_SPEED;

            phys_->set_velocity(eid2pid_.at(eid), vx, vy, 0.f);

            t.yaw += yawRate * 1.8f * dt_s;
            if (t.yaw > 3.14159265f) t.yaw -= 6.28318531f;
            if (t.yaw < -3.14159265f) t.yaw += 6.28318531f;
            state.set_transform(eid, t);
            state.set_anim(eid, a);
        }
        for (auto& kv : input_) kv.second.touched = false;

        phys_->step(dt_s);

        for (const auto& kv : eid2pid_) {
            const uint32_t eid = kv.first;
            RiftPhys::Pose p{};
            if (!phys_->get_pose(kv.second, p)) continue;
            RFS::Transform t{}; RFS::Anim a{};
            if (!state.try_get(eid, &t, &a)) continue;
            t.px = p.px; t.py = p.py; t.pz = p.pz;
            state.set_transform(eid, t);
            state.set_anim(eid, a);
        }
    }

private:
    struct InputState { float strafe{ 0 }, forward{ 0 }, yawRate{ 0 }; bool touched{ false }; };
    bool zUp_{ true };
    std::unique_ptr<RiftPhys::IRiftPhysics> phys_{};
    std::unordered_map<uint32_t, uint32_t> eid2pid_;
    std::unordered_map<uint32_t, InputState> input_;
};

// ===================== RiftNet transport =====================
class RiftNetTransport {
public:
    RiftNetTransport() = default;
    ~RiftNetTransport() {
        if (server_) { rift_server_stop(server_); rift_server_destroy(server_); }
    }

    bool init(uint16_t listen_port) {
        const char* bind_addrs[] = { "0.0.0.0", "127.0.0.1" };
        for (const char* addr : bind_addrs) {
            uint16_t port = listen_port;
            for (int attempt = 0; attempt < 16; ++attempt) {
                RiftServerConfig cfg{};
                cfg.host_address = addr;
                cfg.port = port;
                cfg.event_callback = &RiftNetTransport::on_event_trampoline;
                cfg.user_data = this;

                server_ = rift_server_create(&cfg);
                if (!server_) { std::cerr << "RiftNet: rift_server_create failed for " << addr << ":" << port << "\n"; return false; }
                const RiftResult rr = rift_server_start(server_);
                if (rr == RIFT_SUCCESS) {
                    std::cout << "RiftNet: listening on " << addr << ":" << port << "\n";
                    return true;
                }
                std::cerr << "RiftNet: start failed (code=" << (int)rr << ") on " << addr << ":" << port << ", retrying...\n";
                rift_server_destroy(server_); server_ = nullptr; ++port;
            }
        }
        std::cerr << "RiftNet: ERROR — unable to bind/start after retries.\n";
        return false;
    }

    std::pair<uint32_t, uint32_t> pump_incoming(EventBus& bus) {
        std::vector<std::vector<uint8_t>> local;
        {
            std::lock_guard<std::mutex> lk(inbox_mtx_);
            local.swap(inbox_);
        }
        uint32_t count = 0, bytes = 0;
        for (auto& payload : local) {
            bytes += (uint32_t)payload.size();
            if (payload.size() == sizeof(EvInput)) {
                EvInput ev{}; std::memcpy(&ev, payload.data(), sizeof(EvInput));
                bus.publish_t(Stage::PrePhys, EVT_INPUT, 100, PROD_HANDLER, ev);
                ++count;
            }
        }
        return { count, bytes };
    }

    // *** ENTITIES: drain connection events (to be handled on sim thread)
    struct ConnEvent { enum Type { Connect, Disconnect } type; RiftClientId cid; };
    void drain_conn_events(std::vector<ConnEvent>& out) {
        std::lock_guard<std::mutex> lk(conn_mtx_);
        out.swap(conn_events_);
    }

    void send_snapshot(const std::vector<uint8_t>& frame) {
        if (!server_ || frame.empty()) return;
        rift_server_broadcast(server_, frame.data(), (uint32_t)frame.size());
        std::lock_guard<std::mutex> lock(clients_mtx_);
        frames_sent_ += clients_.size();
        bytes_sent_ += frame.size() * clients_.size();
    }
    
    void send_to(RiftClientId cid, const void* data, uint32_t size) {
        if (!server_ || !data || size == 0) return;
        rift_server_send(server_, cid, static_cast<const uint8_t*>(data), size);
    }

    size_t frames_sent() const { return frames_sent_; }
    size_t bytes_sent()  const { return bytes_sent_; }
    bool   consume_need_baseline() { return need_global_baseline_.exchange(false, std::memory_order_acq_rel); }

private:
    static void on_event_trampoline(const RiftEvent* ev, void* user) {
        auto* self = static_cast<RiftNetTransport*>(user);
        if (!self || !ev) return;
        self->on_event(ev);
    }

    void on_event(const RiftEvent* ev) {
        switch (ev->type) {
        case RIFT_EVENT_CLIENT_CONNECTED: {
            {
                std::lock_guard<std::mutex> lock(clients_mtx_);
                clients_.insert(ev->data.client_id);
                need_global_baseline_.store(true, std::memory_order_release);
            }
            // *** ENTITIES: queue connect event
            {
                std::lock_guard<std::mutex> lk(conn_mtx_);
                conn_events_.push_back(ConnEvent{ ConnEvent::Connect, ev->data.client_id });
            }
            break;
        }
        case RIFT_EVENT_CLIENT_DISCONNECTED: {
            {
                std::lock_guard<std::mutex> lock(clients_mtx_);
                clients_.erase(ev->data.client_id);
            }
            // *** ENTITIES: queue disconnect event
            {
                std::lock_guard<std::mutex> lk(conn_mtx_);
                conn_events_.push_back(ConnEvent{ ConnEvent::Disconnect, ev->data.client_id });
            }
            break;
        }
        case RIFT_EVENT_PACKET_RECEIVED: {
            const RiftPacket& p = ev->data.packet;
            if (p.size == 0 || p.data == nullptr) return;
            std::lock_guard<std::mutex> lk(inbox_mtx_);
            inbox_.emplace_back(p.data, p.data + p.size);
            break;
        }
        default: break;
        }
    }

private:
    RiftServerHandle server_ = nullptr;

    std::mutex clients_mtx_;
    std::unordered_set<RiftClientId> clients_;

    std::mutex inbox_mtx_;
    std::vector<std::vector<uint8_t>> inbox_;

    // *** ENTITIES: connection event queue
    std::mutex conn_mtx_;
    std::vector<ConnEvent> conn_events_;

    std::atomic<size_t> frames_sent_{ 0 };
    std::atomic<size_t> bytes_sent_{ 0 };
    std::atomic<bool>   need_global_baseline_{ false };
};

// ===================== Server skeleton =====================
class RiftSyncServer {
public:
    RiftSyncServer() : physics_(std::make_unique<PhysBridge>(true)) {}

    bool init(uint32_t dt_us, uint64_t start_tick) {
        clock_.init(dt_us, start_tick);
        bus_.init({ RFK::BUS_CAPACITY });
        snap_.reserve(RFK::SNAP_RESERVE_BYTES);

        bus_.register_handler(Stage::PrePhys, EVT_INPUT, &RiftSyncServer::on_input_static, this);

        physics_->init_world();

#if RIFT_DELTA_SNAPSHOTS
        const double tps = 1'000'000.0 / (double)dt_us;
        const uint32_t baseline_ticks = (uint32_t)std::llround(RFK::BASELINE_SECS * tps);
        snap_.configure(baseline_ticks ? baseline_ticks : 1u, RFK::EPS_POS, RFK::EPS_YAW);
        snap_.force_baseline_next();
        std::cout << "[DeltaSnapshots=ON] baseline_ticks=" << (baseline_ticks ? baseline_ticks : 1)
            << " eps_pos=" << RFK::EPS_POS << " eps_yaw=" << RFK::EPS_YAW << "\n";
#else
        std::cout << "[DeltaSnapshots=OFF]\n";
#endif
#if RFS_HAS_SELF_CHECK
        selfcheck_.reset();
#endif
        cnt_.window_start_tick = start_tick;
        cnt_.frames_sent_start = net_.frames_sent();

        budgets_.begin_window(RFK::LOG_WINDOW_TICKS);
        return true;
    }

    bool start_network(uint16_t port) { return net_.init(port); }
    bool start_record(const std::string& path) { return rec_.begin(path, clock_.dt_us(), clock_.tick()); }

    void spawn_entities(uint32_t n) {
        state_.reserve(state_.alive_count() + n);
        for (uint32_t i = 0; i < n; ++i) {
            uint32_t id = state_.create();
            Transform t{}; t.px = float(i) * 0.5f; t.py = RFK::TOPDOWN_PLANE_Y; t.pz = 0.0f; t.yaw = 0.0f;
            state_.set_transform(id, t);
            Anim a{}; a.state = uint16_t(i % 4); state_.set_anim(id, a);
            ids_.push_back(id);
            physics_->on_spawn(id, t);
        }
        std::cout << "Spawned " << n << " entities\n";
    }

    void tick_once() {
        using Perf::ScopeTimer;
        const uint64_t t = clock_.tick();
        bus_.begin_tick(t);

        // *** ENTITIES: handle connect/disconnect events on sim thread
        handle_conn_events();

        // inbound
        {
            ScopeTimer TT;
            auto [inputs_cnt, inputs_bytes] = net_.pump_incoming(bus_);
            budgets_.pump.sample(TT.elapsed_ns());
            cnt_.inputs_in_window += inputs_cnt;
            cnt_.input_bytes_in_window += inputs_bytes;
        }

        // optional autopilot
        if constexpr (RFK::DEMO_AUTOPILOT) {
            if (!ids_.empty()) {
                const float dt = clock_.dt_us() / 1'000'000.0f;
                const float ang = float(t % (RFK::LOG_WINDOW_TICKS * 10)) * 0.01f;
                EvInput in{ ids_[0], 0.75f * dt * std::cos(ang), 0.75f * dt * std::sin(ang), 0.0f, 0.0f, 0u };
                bus_.publish_t(Stage::PrePhys, EVT_INPUT, 100, PROD_HANDLER, in);
                ++cnt_.events_published;
            }
        }

        // PrePhys merge/dispatch
        { ScopeTimer TT; bus_.end_stage(Stage::PrePhys);       budgets_.merge.sample(TT.elapsed_ns()); }
        { ScopeTimer TT; bus_.dispatch_stage(Stage::PrePhys);  budgets_.dispatch.sample(TT.elapsed_ns()); }

        // physics
        { ScopeTimer TT; physics_->step(clock_.dt_us() / 1'000'000.0f, state_); budgets_.phys.sample(TT.elapsed_ns()); }

        // baseline if new client
        if (net_.consume_need_baseline()) { snap_.force_baseline_next(); }

        // snapshot build + send
        SnapshotStats stats{};
        {
            ScopeTimer TT;
            const bool ok = snap_.build(state_, t, last_snapshot_tick_, &stats);
            (void)ok;
            budgets_.snap.sample(TT.elapsed_ns());
        }

        // *** NEW: update snapshot counters for window stats ***
        cnt_.snapshot_bytes += stats.frame_bytes;
        cnt_.snapshot_entities = state_.alive_count();
#if RIFT_DELTA_SNAPSHOTS
        if (stats.frame_type == RFH_BASELINE) ++cnt_.frames_baseline; else ++cnt_.frames_delta;
        cnt_.delta_spawns += stats.delta_spawns;
        cnt_.delta_updates += stats.delta_updates;
        cnt_.delta_destroys += stats.delta_destroys;
#endif

        {
            ScopeTimer TT;
            net_.send_snapshot(snap_.frame());
            budgets_.send.sample(TT.elapsed_ns());
        }
        last_snapshot_tick_ = t;

#if RFS_HAS_SELF_CHECK
        selfcheck_.on_frame(snap_.frame(), hash_as_client_sees(snap_.frame()));
#endif

        bus_.clear_tick();
        clock_.step();

        // window stats
        if ((t > 0) && (t % RFK::LOG_WINDOW_TICKS) == 0ull) {
            budgets_.end_window_apply();
#if RFSNAP_HAS_LOW_LATENCY_SWITCH
            if (budgets_.degrade_compression) snap_.set_low_latency_mode(true);
#endif
#if RFS_STATE_HAS_INTEREST_BUDGET_SWITCH
            if (budgets_.degrade_interest) state_.set_interest_budget_low();
#endif
            print_window_stats(t, stats);
            reset_window_counters(t);
            budgets_.begin_window(RFK::LOG_WINDOW_TICKS);
        }
    }

    void shutdown() {
        rec_.end();
    }

private:

    // *** ENTITIES: spawn a player entity for a given client
    uint32_t spawn_player_for(RiftClientId cid) {
        state_.reserve(state_.alive_count() + 1);
        const uint32_t id = state_.create();
        CtrlAssign ca{ CTRL_MAGIC, id };
        net_.send_to(cid, &ca, sizeof(ca));
        std::cout << "[assign] client=" << cid << " -> eid=" << id << "\n";
        Transform t{};
        t.px = 0.0f; t.py = RFK::TOPDOWN_PLANE_Y; t.pz = 0.0f; t.yaw = 0.0f;
        state_.set_transform(id, t);
        Anim a{}; a.state = 0; state_.set_anim(id, a);
        ids_.push_back(id);
        physics_->on_spawn(id, t);
        owned_[cid].push_back(id);
        std::cout << "[conn] spawn player eid=" << id << " for client=" << cid << "\n";
        return id;
    }

    // *** ENTITIES: destroy entity (physics + state + local indices)
    void destroy_entity(uint32_t id) {
        physics_->on_destroy(id);
        // If your API differs, replace with the correct call:
        state_.destroy(id); // <-- adjust if needed (e.g., state_.erase / state_.remove)
        // maintain ids_ vector used by demo/autopilot
        auto it = std::find(ids_.begin(), ids_.end(), id);
        if (it != ids_.end()) { *it = ids_.back(); ids_.pop_back(); }
    }

    // *** ENTITIES: drain conn events and apply
    void handle_conn_events() {
        std::vector<RiftNetTransport::ConnEvent> ces;
        net_.drain_conn_events(ces);
        for (const auto& ev : ces) {
            if (ev.type == RiftNetTransport::ConnEvent::Connect) {
                spawn_player_for(ev.cid);
                // baseline already forced by transport flag
            }
            else { // Disconnect
                auto it = owned_.find(ev.cid);
                if (it != owned_.end()) {
                    for (uint32_t id : it->second) destroy_entity(id);
                    owned_.erase(it);
                }
                std::cout << "[conn] cleanup entities for client=" << ev.cid << "\n";
            }
        }
    }

private:
    static void on_input_static(const EvtHeader&, const void* payload, size_t bytes, void* user) {
        auto* self = static_cast<RiftSyncServer*>(user);
        if (bytes != sizeof(EvInput)) return;
        EvInput ev{}; std::memcpy(&ev, payload, sizeof(EvInput));
        if (ev.id == 0) return; // no assignment yet → ignore
        self->physics_->apply_input(ev.id, ev.mx, ev.my, ev.ax);
    }


    void print_window_stats(uint64_t tick, const SnapshotStats& last_stats) {
        auto pct = [&](Perf::BudgetMeter& m)->std::pair<double, double> { return { m.pct_ms(0.95), m.pct_ms(0.99) }; };

        auto [p95_pump, p99_pump] = pct(budgets_.pump);
        auto [p95_merge, p99_merge] = pct(budgets_.merge);
        auto [p95_disp, p99_disp] = pct(budgets_.dispatch);
        auto [p95_phys, p99_phys] = pct(budgets_.phys);
        auto [p95_snap, p99_snap] = pct(budgets_.snap);
        auto [p95_send, p99_send] = pct(budgets_.send);

        std::cout << "tick=" << tick
            << " ents=" << state_.alive_count()
            << " last_frame_bytes=" << last_stats.frame_bytes << "\n";

        std::cout << "  window=[" << cnt_.window_start_tick << ".." << tick << "]"
            << " | inputs=" << cnt_.inputs_in_window << " (" << cnt_.input_bytes_in_window << "B)"
            << " | dispatch_ms=" << (budgets_.dispatch.avg_ms())
            << " | snapshot_ms=" << (budgets_.snap.avg_ms())
            << " | avg_bytes/f=" << (cnt_.snapshot_bytes / RFK::LOG_WINDOW_TICKS);

#if RIFT_DELTA_SNAPSHOTS
        std::cout << " | baselines=" << cnt_.frames_baseline
            << " | deltas=" << cnt_.frames_delta
            << " | d(sp/u/de)=" << cnt_.delta_spawns << "/" << cnt_.delta_updates << "/" << cnt_.delta_destroys;
#endif
        std::cout << "\n";

        std::cout << "  budgets avg_ms: pump=" << budgets_.pump.avg_ms()
            << " merge=" << budgets_.merge.avg_ms()
            << " disp=" << budgets_.dispatch.avg_ms()
            << " phys=" << budgets_.phys.avg_ms()
            << " snap=" << budgets_.snap.avg_ms()
            << " send=" << budgets_.send.avg_ms()
            << (budgets_.degrade_compression ? " | DEG:cmp" : "")
            << (budgets_.degrade_interest ? " | DEG:int" : "")
            << "\n";

        std::cout << "  p95_ms: pump=" << p95_pump << " merge=" << p95_merge << " disp=" << p95_disp
            << " phys=" << p95_phys << " snap=" << p95_snap << " send=" << p95_send << "\n";
        std::cout << "  p99_ms: pump=" << p99_pump << " merge=" << p99_merge << " disp=" << p99_disp
            << " phys=" << p99_phys << " snap=" << p99_snap << " send=" << p99_send << "\n";
    }

    void reset_window_counters(uint64_t tick) {
        cnt_.window_start_tick = tick + 1;
        cnt_.events_published = 0;
        cnt_.merge_ns = cnt_.dispatch_ns = cnt_.snapshot_ns = 0;
        cnt_.snapshot_bytes = cnt_.snapshot_entities = 0;
        cnt_.inputs_in_window = 0;
        cnt_.input_bytes_in_window = 0;
#if RIFT_DELTA_SNAPSHOTS
        cnt_.frames_baseline = 0;
        cnt_.frames_delta = 0;
        cnt_.delta_spawns = 0;
        cnt_.delta_updates = 0;
        cnt_.delta_destroys = 0;
#endif
    }

private:
    RtClock          clock_{};
    RtRecorder       rec_{};
    EventBus         bus_{};
    State            state_{};
    SnapshotBuilderT snap_{};
    RiftNetTransport net_{};
    std::unique_ptr<PhysBridge> physics_{};

    uint64_t last_snapshot_tick_{ 0 };
    std::vector<uint32_t> ids_{};

    // *** ENTITIES: ownership map (client -> owned EIDs)
    std::unordered_map<RiftClientId, std::vector<uint32_t>> owned_{};

    struct Counters {
        uint64_t window_start_tick = 0;
        uint32_t events_published = 0;
        uint64_t merge_ns = 0;
        uint64_t dispatch_ns = 0;
        uint64_t snapshot_ns = 0;
        uint64_t snapshot_bytes = 0;
        uint64_t snapshot_entities = 0;
        uint32_t inputs_in_window = 0;
        uint32_t input_bytes_in_window = 0;
#if RIFT_DELTA_SNAPSHOTS
        uint32_t frames_baseline = 0;
        uint32_t frames_delta = 0;
        uint64_t delta_spawns = 0;
        uint64_t delta_updates = 0;
        uint64_t delta_destroys = 0;
#endif
        size_t   frames_sent_start = 0;
    } cnt_{};

#if RFS_HAS_SELF_CHECK
    RiftSelfCheck selfcheck_{};
#endif

    Perf::Budgets budgets_{};
};



// ===================== main() =====================
int main() {
    TimerResolutionScope _hires(20);
    Logger::Init();

    std::cout << "--- RiftSyncServer (RiftPhys integrated, top-down) ---\n";
    try {
        RiftSyncServer server;
        if (!server.init(RFK::DT_US, 0)) { std::cerr << "ERROR: init failed\n"; return 1; }
        if (!server.start_network(RFK::LISTEN_PORT)) { std::cerr << "ERROR: network init failed\n"; return 2; }
        if (!server.start_record("rss_demo.rec")) { std::cerr << "WARNING: recorder.begin failed\n"; }

        server.spawn_entities(RFK::ENTS);

        const double hertz = 1'000'000.0 / RFK::DT_US;
        std::cout << "Starting loop at " << hertz << " Hz. Press ENTER to stop.\n";

        std::jthread loop([&](std::stop_token st) {
            const auto tick_dur = std::chrono::microseconds(RFK::DT_US);
            while (!st.stop_requested()) {
                auto t0 = std::chrono::steady_clock::now();
                server.tick_once();
                auto t1 = std::chrono::steady_clock::now();
                auto el = t1 - t0;
                if (el < tick_dur) std::this_thread::sleep_for(tick_dur - el);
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
