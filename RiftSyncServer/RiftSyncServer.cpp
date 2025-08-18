// RiftSyncServer.cpp — RiftNet C-API server with swappable physics stub
// Build: VS2022 (/std:c++20). No PCH in this TU.
//
// Feature toggles
#define RIFT_DELTA_SNAPSHOTS 1

// ————— C++ std —————
#include <atomic>
#include <cassert>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_set>
#include <vector>

// ————— Rift core —————
#include "RiftTime.hpp"
#include "RiftEventBus.hpp"
#include "RiftState.hpp"
#include "rfh_public.hpp"

// ————— Snapshots —————
#if RIFT_DELTA_SNAPSHOTS
#include "include/RiftDeltaSnapshot/RiftDeltaSnapshot.hpp"
using SnapshotBuilderT = RFSnap::DeltaSnapshotBuilder;
#else
#include "RiftSnapshot.hpp"
using SnapshotBuilderT = RFSnap::SnapshotBuilder;
#endif

// ————— Optional self-check —————
#if __has_include("RiftSelfCheck.hpp")
#include "RiftSelfCheck.hpp"
#define RFS_HAS_SELF_CHECK 1
#else
#define RFS_HAS_SELF_CHECK 0
#endif

// ————— Transport (RiftNet C-API) —————
#include "RiftServer.hpp"
#include "RiftCommon.hpp"

// ————— Timer resolution helper (Windows) —————
#include "../../utilities/TimerResolution/TimerResolution.hpp"

// ————— Logger (your utility) —————
#include "../../utilities/logger/Logger.hpp"

// Namespaces
using namespace RFT;    // time/replay
using namespace RFB;    // event bus
using namespace RFS;    // state
using namespace RFSnap; // snapshot builder
using namespace RFH;    // handler schemas
using RiftNet::Logging::Logger;

// =========================== KNOBS ===========================
namespace RFK {
    // Tick & run
    static constexpr uint32_t DT_US = 8333;      // 120 Hz tick
    static constexpr uint32_t ENTS = 1024;

    // Window logging
    static constexpr uint32_t LOG_WINDOW_TICKS = 120; // ~1s at 120 Hz

    // Bus & snapshot
    static constexpr uint32_t BUS_CAPACITY = 200'000;
    static constexpr size_t   SNAP_RESERVE_BYTES = 8192;

    // Demo motion (input stub)
    static constexpr float DEMO_SPEED = 0.75f; // units/s

    // Delta policy
    static constexpr double BASELINE_SECS = 5.0;
    static constexpr float  EPS_POS = 1e-3f;
    static constexpr float  EPS_YAW = 1e-3f;

    // Networking
    static constexpr uint16_t LISTEN_PORT = 8888;
}
// ============================================================

// Events
static constexpr uint16_t EVT_INPUT = 1;   // PrePhys
static constexpr uint16_t PROD_HANDLER = 10;  // produced by handler thread

struct EvInput { uint32_t id; float mx, my; float ax, ay; uint32_t buttons; };

// ========== Physics interface & stub (easy to swap later) ==========
namespace RFPhys {

    struct Body {
        float vx{ 0 }, vy{ 0 }, vz{ 0 };
        bool  dynamic{ true };
    };

    class IPhysicsBackend {
    public:
        virtual ~IPhysicsBackend() = default;

        // Called by server when inputs arrive (per-tick during PrePhys).
        virtual void apply_input(const EvInput& ev, RFS::State& state) = 0;

        // One integration step per tick.
        virtual void step(float dt_s, RFS::State& state) = 0;

        // Lifecycle (optional)
        virtual void on_spawn(uint32_t /*id*/, const RFS::Transform& /*t*/, const RFS::Anim& /*a*/) {}
        virtual void on_destroy(uint32_t /*id*/) {}
    };

    // Extremely lightweight “flat plane @ y=0 + gravity” stub.
    // - Uses a tiny velocity map on-demand
    // - No allocation churn / physics islands
    // - Movement from inputs is applied directly to Transform (like your prior demo)
    class PhysicsStub final : public IPhysicsBackend {
    public:
        explicit PhysicsStub(float gravity = -9.8f, float groundY = 0.f, float damping = 0.98f)
            : g_(gravity), groundY_(groundY), damping_(damping) {
        }

        void apply_input(const EvInput& ev, RFS::State& state) override {
            // Keep demo behavior: apply input deltas directly (client-authoritative demo).
            RFS::Transform t{}; RFS::Anim a{};
            if (!state.try_get(ev.id, &t, &a)) return;
            t.px += ev.mx; t.py += ev.my; // 2D plane demo controls
            state.set_transform(ev.id, t);
            state.set_anim(ev.id, a);
            // If you want impulse-based motion later:
            // auto& b = bodies_[ev.id]; b.vx += ev.ax; b.vy += ev.ay;
        }

        void step(float dt_s, RFS::State& state) override {
            // Minimal integration:
            // - Optional: update velocities if present
            // - Apply gravity
            // - Clamp to ground plane y=0 with simple inelastic collision
            state.enumerate_views([&](uint32_t id, const RFS::Transform& t0, const RFS::Anim& a0) {
                RFS::Transform t = t0;

                // If we ever added velocities, we’d integrate here (kept disabled by default)
                auto it = bodies_.find(id);
                if (it != bodies_.end() && it->second.dynamic) {
                    auto& b = it->second;
                    b.vy += g_ * dt_s;
                    t.px += b.vx * dt_s;
                    t.py += b.vy * dt_s;
                    t.pz += b.vz * dt_s;
                    b.vx *= damping_; b.vy *= damping_; b.vz *= damping_;
                }

                // Ground plane
                if (t.py < groundY_) {
                    t.py = groundY_;
                    if (it != bodies_.end()) it->second.vy = 0.f;
                }

                state.set_transform(id, t);
                state.set_anim(id, a0);
                return true;
                });
        }

        void on_spawn(uint32_t id, const RFS::Transform&, const RFS::Anim&) override {
            // Only create a body when/if needed; leave empty by default
            (void)id;
        }

        void on_destroy(uint32_t id) override {
            bodies_.erase(id);
        }

    private:
        float g_;
        float groundY_;
        float damping_;
        std::unordered_map<uint32_t, Body> bodies_;
    };

} // namespace RFPhys

// ===================== RiftNet transport (C API) =====================
class RiftNetTransport {
public:
    RiftNetTransport() = default;
    ~RiftNetTransport() {
        if (server_) {
            rift_server_stop(server_);
            rift_server_destroy(server_);
        }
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
                if (!server_) {
                    std::cerr << "RiftNet: rift_server_create failed for " << addr << ":" << port << "\n";
                    return false; // creation failure is fatal
                }

                const RiftResult rr = rift_server_start(server_);
                if (rr == RIFT_SUCCESS) {
                    std::cout << "RiftNet: listening on " << addr << ":" << port << "\n";
                    return true;
                }

                std::cerr << "RiftNet: start failed (code=" << static_cast<int>(rr)
                    << ") on " << addr << ":" << port << ", retrying...\n";
                rift_server_destroy(server_);
                server_ = nullptr;
                ++port;
            }
        }
        std::cerr << "RiftNet: ERROR — unable to bind/start after retries.\n";
        return false;
    }

    void pump_incoming(EventBus& bus) {
        std::vector<std::vector<uint8_t>> local;
        {
            std::lock_guard<std::mutex> lk(inbox_mtx_);
            local.swap(inbox_);
        }
        for (auto& payload : local) {
            if (payload.size() == sizeof(EvInput)) {
                EvInput ev{};
                std::memcpy(&ev, payload.data(), sizeof(EvInput));
                bus.publish_t(Stage::PrePhys, EVT_INPUT, 100, PROD_HANDLER, ev);
            }
        }
    }

    void send_snapshot(const std::vector<uint8_t>& frame) {
        if (!server_ || frame.empty()) return;
        rift_server_broadcast(server_, frame.data(), static_cast<uint32_t>(frame.size()));
        // For stats: track by client count
        std::lock_guard<std::mutex> lock(clients_mtx_);
        frames_sent_ += clients_.size();
        bytes_sent_ += frame.size() * clients_.size();
    }

    size_t frames_sent() const { return frames_sent_; }
    size_t bytes_sent()  const { return bytes_sent_; }
    RiftServerHandle get_handle() const { return server_; }

private:
    static void on_event_trampoline(const RiftEvent* ev, void* user) {
        auto* self = static_cast<RiftNetTransport*>(user);
        if (!self || !ev) return;
        self->on_event(ev);
    }

    void on_event(const RiftEvent* ev) {
        switch (ev->type) {
        case RIFT_EVENT_CLIENT_CONNECTED: {
            std::lock_guard<std::mutex> lock(clients_mtx_);
            clients_.insert(ev->data.client_id);
            break;
        }
        case RIFT_EVENT_CLIENT_DISCONNECTED: {
            std::lock_guard<std::mutex> lock(clients_mtx_);
            clients_.erase(ev->data.client_id);
            break;
        }
        case RIFT_EVENT_PACKET_RECEIVED: {
            const RiftPacket& p = ev->data.packet;
            if (p.size == 0 || p.data == nullptr) return;
            // Enqueue with client id (if ever needed later)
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

    std::atomic<size_t> frames_sent_{ 0 };
    std::atomic<size_t> bytes_sent_{ 0 };
};

// ===================== Server skeleton =====================
class RiftSyncServer {
public:
    RiftSyncServer()
        : physics_(std::make_unique<RFPhys::PhysicsStub>()) {
    }

    bool init(uint32_t dt_us, uint64_t start_tick) {
        clock_.init(dt_us, start_tick);
        bus_.init({ RFK::BUS_CAPACITY });
        snap_.reserve(RFK::SNAP_RESERVE_BYTES);

        // Input routing
        bus_.register_handler(Stage::PrePhys, EVT_INPUT, &RiftSyncServer::on_input_static, this);

        // Delta config
#if RIFT_DELTA_SNAPSHOTS
        {
            const double tps = 1'000'000.0 / static_cast<double>(dt_us);
            const uint32_t baseline_ticks = static_cast<uint32_t>(std::llround(RFK::BASELINE_SECS * tps));
            snap_.configure(baseline_ticks == 0 ? 1u : baseline_ticks, RFK::EPS_POS, RFK::EPS_YAW);
            std::cout << "[DeltaSnapshots=ON] baseline_ticks=" << (baseline_ticks == 0 ? 1 : baseline_ticks)
                << " eps_pos=" << RFK::EPS_POS << " eps_yaw=" << RFK::EPS_YAW << "\n";
        }
#else
        std::cout << "[DeltaSnapshots=OFF] Using baseline-only builder\n";
#endif
#if RFS_HAS_SELF_CHECK
        selfcheck_.reset();
#endif
        cnt_.window_start_tick = start_tick;
        cnt_.frames_sent_start = net_.frames_sent();
        return true;
    }

    bool start_network(uint16_t port) { return net_.init(port); }
    bool start_record(const std::string& path) { return rec_.begin(path, clock_.dt_us(), clock_.tick()); }

    void spawn_entities(uint32_t n) {
        state_.reserve(state_.alive_count() + n);
        for (uint32_t i = 0; i < n; ++i) {
            uint32_t id = state_.create();
            Transform t{}; t.px = float(i) * 0.5f; t.py = 0.0f; t.pz = 0.0f; t.yaw = 0.0f;
            state_.set_transform(id, t);
            Anim a{}; a.state = uint16_t(i % 4); state_.set_anim(id, a);
            ids_.push_back(id);
            physics_->on_spawn(id, t, a);
        }
        std::cout << "Spawned " << n << " entities\n";
    }

    void tick_once() {
        const uint64_t t = clock_.tick();
        bus_.begin_tick(t);

        // 1) Pump inbound packets → EVT_INPUT(s)
        net_.pump_incoming(bus_);

        // 2) Inject a deterministic demo input so we can see motion w/out a client
        if (!ids_.empty()) {
            const float dt = clock_.dt_us() / 1'000'000.0f;
            const float ang = float(t % (RFK::LOG_WINDOW_TICKS * 10)) * 0.01f;
            EvInput in{ ids_[0], RFK::DEMO_SPEED * dt * std::cos(ang), RFK::DEMO_SPEED * dt * std::sin(ang), 0.0f, 0.0f, 0u };
            bus_.publish_t(Stage::PrePhys, EVT_INPUT, 100, PROD_HANDLER, in);
            ++cnt_.events_published;
        }

        // 3) End/dispatch PrePhys (handlers apply inputs to state)
        auto m0 = now(); bus_.end_stage(Stage::PrePhys); auto m1 = now();
        cnt_.merge_ns += ns(m1 - m0);
        auto d0 = now(); bus_.dispatch_stage(Stage::PrePhys); auto d1 = now();
        cnt_.dispatch_ns += ns(d1 - d0);

        // 4) Physics step (stub)
        physics_->step(clock_.dt_us() / 1'000'000.0f, state_);

        // 5) Build and send snapshot
        SnapshotStats stats{};
        auto s0 = now(); const bool ok = snap_.build(state_, t, last_snapshot_tick_, &stats); auto s1 = now();
        (void)ok;
        cnt_.snapshot_ns += ns(s1 - s0);
        cnt_.snapshot_bytes += stats.frame_bytes;
        cnt_.snapshot_entities += state_.alive_count();
#if RIFT_DELTA_SNAPSHOTS
        if (stats.frame_type == RFH_BASELINE) ++cnt_.frames_baseline; else ++cnt_.frames_delta;
        cnt_.delta_spawns += stats.delta_spawns;
        cnt_.delta_updates += stats.delta_updates;
        cnt_.delta_destroys += stats.delta_destroys;
#endif
        net_.send_snapshot(snap_.frame());
        last_snapshot_tick_ = t;

        // 6) Optional self-check using decoder mirror
#if RFS_HAS_SELF_CHECK
        selfcheck_.on_frame(snap_.frame(), state_.state_hash());
#endif

        // 7) End tick
        bus_.clear_tick();
        clock_.step();

        // 8) Stats once per window
        if ((t > 0) && (t % RFK::LOG_WINDOW_TICKS) == 0ull) {
            print_window_stats(t, stats);
            reset_window_counters(t);
        }
    }

    void shutdown() {
        rec_.end();
        auto handle = net_.get_handle();
        if (handle) {
            rift_server_stop(handle);
        }
    }

private:
    // timing helpers
    using steady = std::chrono::steady_clock;
    static inline steady::time_point now() { return steady::now(); }
    static inline uint64_t ns(steady::duration d) { return std::chrono::duration_cast<std::chrono::nanoseconds>(d).count(); }

    static void on_input_static(const EvtHeader& /*h*/, const void* payload, size_t bytes, void* user) {
        auto* self = static_cast<RiftSyncServer*>(user);
        if (bytes != sizeof(EvInput)) return;
        EvInput ev{}; std::memcpy(&ev, payload, sizeof(EvInput));
        self->physics_->apply_input(ev, self->state_);
    }

    void print_window_stats(uint64_t tick, const SnapshotStats& last_stats) {
        std::cout << "tick=" << tick
            << " ents=" << state_.alive_count()
            << " last_frame_bytes=" << last_stats.frame_bytes << "\n";

        std::cout << "  window=[" << cnt_.window_start_tick << ".." << tick << "]"
            << " | dispatch_ms=" << (cnt_.dispatch_ns / 1'000'000.0)
            << " | snapshot_ms=" << (cnt_.snapshot_ns / 1'000'000.0)
            << " | avg_bytes/f=" << (cnt_.snapshot_bytes / RFK::LOG_WINDOW_TICKS);
#if RIFT_DELTA_SNAPSHOTS
        std::cout << " | baselines=" << cnt_.frames_baseline
            << " | deltas=" << cnt_.frames_delta
            << " | d(sp/u/de)=" << cnt_.delta_spawns << "/" << cnt_.delta_updates << "/" << cnt_.delta_destroys;
#endif
#if RFS_HAS_SELF_CHECK
        std::cout << " "; selfcheck_.heartbeat(cnt_.window_start_tick, tick);
#else
        std::cout << "\n";
#endif
    }

    void reset_window_counters(uint64_t tick) {
        cnt_.window_start_tick = tick + 1;
        cnt_.events_published = 0;
        cnt_.merge_ns = cnt_.dispatch_ns = cnt_.snapshot_ns = 0;
        cnt_.snapshot_bytes = cnt_.snapshot_entities = 0;
        cnt_.frames_sent_start = net_.frames_sent();
#if RIFT_DELTA_SNAPSHOTS
        cnt_.frames_baseline = cnt_.frames_delta = 0;
        cnt_.delta_spawns = cnt_.delta_updates = cnt_.delta_destroys = 0;
#endif
    }

private:
    // core
    RtClock          clock_{};
    RtRecorder       rec_{};
    EventBus         bus_{};
    State            state_{};
    SnapshotBuilderT snap_{};
    RiftNetTransport net_{};
    std::unique_ptr<RFPhys::IPhysicsBackend> physics_;

    // misc
    uint64_t last_snapshot_tick_{ 0 };
    std::vector<uint32_t> ids_{};

    struct Counters {
        uint64_t window_start_tick = 0;
        uint32_t events_published = 0;
        uint64_t merge_ns = 0;
        uint64_t dispatch_ns = 0;
        uint64_t snapshot_ns = 0;
        uint64_t snapshot_bytes = 0;
        uint64_t snapshot_entities = 0;
        size_t   frames_sent_start = 0;
#if RIFT_DELTA_SNAPSHOTS
        uint32_t frames_baseline = 0;
        uint32_t frames_delta = 0;
        uint64_t delta_spawns = 0;
        uint64_t delta_updates = 0;
        uint64_t delta_destroys = 0;
#endif
    } cnt_{};

#if RFS_HAS_SELF_CHECK
    RiftSelfCheck selfcheck_{};
#endif
};

// ===================== main() =====================
int main() {
    TimerResolutionScope _hires(20);
    Logger::Init();

    std::cout << "--- RiftSyncServer (physics stub) ---\n";

    try {
        RiftSyncServer server;
        if (!server.init(RFK::DT_US, 0)) {
            std::cerr << "ERROR: init failed\n"; return 1;
        }
        if (!server.start_network(RFK::LISTEN_PORT)) {
            std::cerr << "ERROR: network init failed\n"; return 2;
        }
        if (!server.start_record("rss_demo.rec")) {
            std::cerr << "WARNING: recorder.begin failed\n";
        }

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
    catch (const std::exception& e) {
        std::cerr << "Fatal exception: " << e.what() << "\n";
    }
    catch (...) {
        std::cerr << "Fatal exception: unknown\n";
    }
    return 99;
}
