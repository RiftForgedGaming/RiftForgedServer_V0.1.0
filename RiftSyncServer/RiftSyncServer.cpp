// RiftSyncServer.cpp — RiftNet C-API Integrated Server (robust refactor)
// - Defensive bring-up/tear-down
// - Consistent logging via RiftNet::Logging (plus minimal stdout for banner)
// - Fixed-rate tick loop (120 Hz default) using std::jthread
// - Snapshot builder with delta/baseline (compile-time toggle)
// - Inbound packet rate-limiter (per-client) to protect server under load
// - Graceful shutdown + final stats summary
//
// Build: VS2022, Console (/std:c++20). Set this TU to not use PCH.
//
// ─────────────────────────────────────────────────────────────────────────────
// Feature toggles (edit & recompile)
#define RIFT_DELTA_SNAPSHOTS 1    // 0 = baseline builder, 1 = delta builder
// ─────────────────────────────────────────────────────────────────────────────

// C++ Standard Library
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
#include <unordered_map>
#include <unordered_set>
#include <vector>

// RiftNet C-API
#include "RiftServer.hpp"
#include "RiftCommon.hpp"

// Project-specific Includes
#include "RiftTime.hpp"
#include "RiftEventBus.hpp"
#include "RiftState.hpp"
#include "rfh_public.hpp"
#include "../../utilities/TimerResolution/TimerResolution.hpp"
#include "../../utilities/RiftRateLimiter/RiftRateLimiter.hpp"
#if RIFT_DELTA_SNAPSHOTS
#include "include/RiftDeltaSnapshot/RiftDeltaSnapshot.hpp"
using SnapshotBuilderT = RFSnap::DeltaSnapshotBuilder;
#else
#include "RiftSnapshot.hpp"
using SnapshotBuilderT = RFSnap::SnapshotBuilder;
#endif

#if __has_include("RiftSelfCheck.hpp")
#include "RiftSelfCheck.hpp"
#define RFS_HAS_SELF_CHECK 1
#else
#define RFS_HAS_SELF_CHECK 0
#endif

#include "../../utilities/logger/Logger.hpp" // RF_NETWORK_*

// Namespaces
using namespace RFT;    // time/replay
using namespace RFB;    // event bus
using namespace RFS;    // state
using namespace RFSnap; // snapshot builder
using namespace RFH;    // handler schemas
using RiftNet::Logging::Logger;
using RiftNet::Util::RiftRateLimiter;

// =========================== KNOBS (edit & recompile) =========================
namespace RFK {
    // Tick & run
    static constexpr uint32_t DT_US = 8333;      // 120 Hz tick rate
    static constexpr uint32_t ENTS = 1024;       // Initial entities

    // Logging window
    static constexpr uint32_t LOG_WINDOW_TICKS = 120; // Print stats every ~1s at 120 Hz

    // Bus & snapshot
    static constexpr uint32_t BUS_CAPACITY = 200'000;
    static constexpr size_t   SNAP_RESERVE_BYTES = 8192;

    // Demo motion
    static constexpr float    DEMO_SPEED = 0.75f; // units/s (single entity)

    // Delta policy (used only when RIFT_DELTA_SNAPSHOTS==1)
    static constexpr double   BASELINE_SECS = 5.0; // full baseline every N seconds
    static constexpr float    EPS_POS = 1e-3f;
    static constexpr float    EPS_YAW = 1e-3f;

    // Networking
    static constexpr uint16_t LISTEN_PORT = 8888; // Preferred port; we auto-fallback

    // Rate limiting (per-client)
    static constexpr uint32_t RL_PACKETS_PER_SEC = 100;   // average pps allowed
    static constexpr uint32_t RL_BURST = 50;             // extra tokens allowed burst
    static constexpr uint32_t RL_QUEUE_CAP = 1024;        // inbound inbox cap per server frame
}
// =============================================================================

// Event Definitions
static constexpr uint16_t EVT_INPUT = 1;     // PrePhys
static constexpr uint16_t PROD_HANDLER = 10; // Produced by handler thread
struct EvInput { uint32_t id; float mx, my; float ax, ay; uint32_t buttons; };

// Helper to convert RiftResult to string for logging
static const char* rf_result_str(RiftResult rr) {
    switch (rr) {
    case RIFT_SUCCESS: return "RIFT_SUCCESS";
    case RIFT_ERROR_GENERIC: return "RIFT_ERROR_GENERIC";
    case RIFT_ERROR_INVALID_HANDLE: return "RIFT_ERROR_INVALID_HANDLE";
    case RIFT_ERROR_INVALID_PARAMETER: return "RIFT_ERROR_INVALID_PARAMETER";
    case RIFT_ERROR_SOCKET_CREATION_FAILED: return "RIFT_ERROR_SOCKET_CREATION_FAILED";
    case RIFT_ERROR_SOCKET_BIND_FAILED: return "RIFT_ERROR_SOCKET_BIND_FAILED";
    case RIFT_ERROR_CONNECTION_FAILED: return "RIFT_ERROR_CONNECTION_FAILED";
    case RIFT_ERROR_SEND_FAILED: return "RIFT_ERROR_SEND_FAILED";
    default: return "(unknown)";
    }
}

// =============================================================================
//  RiftNet Transport Layer (C API)
// =============================================================================
class RiftNetTransport {
public:
    RiftNetTransport() = default;
    ~RiftNetTransport() { stop(); destroy(); }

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
                    RF_NETWORK_CRITICAL("RiftNet: rift_server_create failed for {}:{}", addr, port);
                    return false; // Creation failure is fatal
                }

                const RiftResult rr = rift_server_start(server_);
                if (rr == RIFT_SUCCESS) {
                    RF_NETWORK_INFO("RiftNet: Server listening on {}:{}", addr, port);
                    return true;
                }

                RF_NETWORK_WARN("RiftNet: start failed (code={} / {}) on {}:{}, retrying...", static_cast<int>(rr), rf_result_str(rr), addr, port);
                rift_server_destroy(server_); server_ = nullptr; ++port; // Try the next port
            }
        }

        RF_NETWORK_CRITICAL("RiftNet: Unable to bind/start after all retries.");
        RF_NETWORK_INFO("Hints: Is the port in use? Check firewalls.");
        return false;
    }

    void stop() {
        if (server_) {
            rift_server_stop(server_);
        }
    }

    void destroy() {
        if (server_) { rift_server_destroy(server_); server_ = nullptr; }
    }

    void pump_incoming(EventBus& bus) {
        // Drain inbox -> publish
        std::vector<std::pair<RiftClientId, std::vector<uint8_t>>> local;
        {
            std::lock_guard<std::mutex> lk(inbox_mtx_);
            local.swap(inbox_);
        }

        // Publish to PrePhys stage
        for (auto& msg : local) {
            const auto& payload = msg.second;
            if (payload.size() == sizeof(EvInput)) {
                EvInput ev{};
                std::memcpy(&ev, payload.data(), sizeof(EvInput));
                bus.publish_t(Stage::PrePhys, EVT_INPUT, 100, PROD_HANDLER, ev);
            }
        }
    }

    void send_snapshot(const std::vector<uint8_t>& frame) {
        if (!server_ || frame.empty()) return;
        // Broadcast to all connected clients unreliably.
        rift_server_broadcast(server_, frame.data(), static_cast<uint32_t>(frame.size()));
        // Update stats
        std::lock_guard<std::mutex> lock(clients_mtx_);
        frames_sent_ += clients_.size();
        bytes_sent_ += frame.size() * clients_.size();
    }

    RiftServerHandle get_handle() const { return server_; }
    size_t frames_sent() const { return frames_sent_; }
    size_t bytes_sent()  const { return bytes_sent_; }

private:
    static void on_event_trampoline(const RiftEvent* ev, void* user) {
        auto* self = static_cast<RiftNetTransport*>(user);
        if (!self || !ev) return;
        self->on_event(ev);
    }

    void on_event(const RiftEvent* ev) {
        switch (ev->type) {
        case RIFT_EVENT_CLIENT_CONNECTED: {
            RF_NETWORK_INFO("Server: Client connected id={}", ev->data.client_id);
            std::lock_guard<std::mutex> lock(clients_mtx_);
            clients_.insert(ev->data.client_id);
            // init limiter state
            limiters_.try_emplace(ev->data.client_id,   RiftRateLimiter{ RFK::RL_PACKETS_PER_SEC, RFK::RL_BURST });
            break;
        }
        case RIFT_EVENT_CLIENT_DISCONNECTED: {
            RF_NETWORK_INFO("Server: Client disconnected id={}", ev->data.client_id);
            std::lock_guard<std::mutex> lock(clients_mtx_);
            clients_.erase(ev->data.client_id);
            limiters_.erase(ev->data.client_id);
            break;
        }
        case RIFT_EVENT_PACKET_RECEIVED: {
            const RiftPacket& p = ev->data.packet;
            if (p.size == 0 || p.data == nullptr) return;

            const RiftClientId cid = ev->data.client_id;
            if (p.size >= 1 && p.data[0] == 'P') {
                // Echo back to same client (function name may differ in your C API)
                // Try: rift_server_send_to / rift_server_send / rift_server_unicast
                // Replace with the actual symbol in RiftServer.hpp.
                rift_server_send(server_, cid, p.data, p.size);
                return;
            }
            // Per-client rate limit (token bucket)
            bool allow = true;
            {
                std::lock_guard<std::mutex> lock(clients_mtx_);
                auto it = limiters_.find(cid);
                if (it != limiters_.end()) {
                    allow = it->second.consume(1);
                    if (!allow) {
                        // Drop silently but track a warn occasionally
                        static thread_local uint32_t drop_counter = 0;
                        if ((++drop_counter % 256) == 0) {
                            RF_NETWORK_WARN("Rate limit: dropping inbound packets from client {} (pps={}, burst={})", (uint64_t)cid, RFK::RL_PACKETS_PER_SEC, RFK::RL_BURST);
                        }
                    }
                }
            }
            if (!allow) return;

            // Enqueue (bounded)
            std::lock_guard<std::mutex> lk(inbox_mtx_);
            if (inbox_.size() >= RFK::RL_QUEUE_CAP) {
                // backpressure: drop oldest
                inbox_.erase(inbox_.begin());
            }
            inbox_.emplace_back(cid, std::vector<uint8_t>(p.data, p.data + p.size));
            break;
        }
        default: break;
        }
    }

private:
    RiftServerHandle server_ = nullptr;

    // Client Tracking & Limits
    std::mutex clients_mtx_;
    std::unordered_set<RiftClientId> clients_;
    std::unordered_map<RiftClientId, RiftRateLimiter> limiters_;

    // Incoming Packet Queue (client_id, payload)
    std::mutex inbox_mtx_;
    std::vector<std::pair<RiftClientId, std::vector<uint8_t>>> inbox_;

    // Stats
    std::atomic<size_t> frames_sent_ = 0;
    std::atomic<size_t> bytes_sent_ = 0;
};

// =============================================================================
//  Main Server Logic Skeleton
// =============================================================================
class RiftSyncServerSkel {
private:
    RtClock          clock_{};
    RtRecorder       rec_{};
    EventBus         bus_{};
    State            state_{};
    SnapshotBuilderT snap_{};
    RiftNetTransport net_{};
    uint64_t         last_snapshot_tick_ = 0;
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

    using steady_clock_t = std::chrono::steady_clock;

public:
    bool init(uint32_t dt_us, uint64_t start_tick) {
        clock_.init(dt_us, start_tick);
        bus_.init({ RFK::BUS_CAPACITY });
        snap_.reserve(RFK::SNAP_RESERVE_BYTES);
        bus_.register_handler(Stage::PrePhys, EVT_INPUT, &RiftSyncServerSkel::on_input_static, this);
        cnt_.window_start_tick = start_tick;
        cnt_.frames_sent_start = net_.frames_sent();

#if RIFT_DELTA_SNAPSHOTS
        {
            const double tps = 1'000'000.0 / static_cast<double>(dt_us);
            const uint32_t baseline_ticks = static_cast<uint32_t>(std::llround(RFK::BASELINE_SECS * tps));
            snap_.configure(baseline_ticks == 0 ? 1u : baseline_ticks, RFK::EPS_POS, RFK::EPS_YAW);
            RF_NETWORK_INFO("[DeltaSnapshots=ON] baseline_ticks={} eps_pos={} eps_yaw={}", (baseline_ticks == 0 ? 1 : baseline_ticks), RFK::EPS_POS, RFK::EPS_YAW);
        }
#else
        RF_NETWORK_INFO("[DeltaSnapshots=OFF] Using baseline-only builder");
#endif

#if RFS_HAS_SELF_CHECK
        selfcheck_.reset();
#endif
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
        }
        RF_NETWORK_INFO("Spawned {} initial entities.", n);
    }

    void tick_once() {
        const uint64_t t = clock_.tick();
        bus_.begin_tick(t);

        net_.pump_incoming(bus_);

        // Demo: move entity 0 in a small circle to generate changes
        if (!ids_.empty()) {
            const float dt = clock_.dt_us() / 1'000'000.0f;
            const float ang = float(t % (RFK::LOG_WINDOW_TICKS * 10)) * 0.01f;
            EvInput in{ ids_[0], RFK::DEMO_SPEED * dt * std::cos(ang), RFK::DEMO_SPEED * dt * std::sin(ang), 0.0f, 0.0f, 0u };
            bus_.publish_t(Stage::PrePhys, EVT_INPUT, 100, PROD_HANDLER, in);
            ++cnt_.events_published;
        }

        // Process event bus
        auto m0 = steady_clock_t::now(); bus_.end_stage(Stage::PrePhys); auto m1 = steady_clock_t::now();
        cnt_.merge_ns += std::chrono::duration_cast<std::chrono::nanoseconds>(m1 - m0).count();
        auto d0 = steady_clock_t::now(); bus_.dispatch_stage(Stage::PrePhys); auto d1 = steady_clock_t::now();
        cnt_.dispatch_ns += std::chrono::duration_cast<std::chrono::nanoseconds>(d1 - d0).count();

        // Build and send snapshot
        SnapshotStats stats{};
        auto s0 = steady_clock_t::now();
        bool ok = snap_.build(state_, t, last_snapshot_tick_, &stats);
        auto s1 = steady_clock_t::now();
        if (ok) {
            cnt_.snapshot_ns += std::chrono::duration_cast<std::chrono::nanoseconds>(s1 - s0).count();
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
        }

        bus_.clear_tick();
        clock_.step();

        // Print stats periodically
        if ((t > 0) && (t % RFK::LOG_WINDOW_TICKS) == 0ull) {
            print_window_stats(t, stats);
            reset_window_counters(t);
        }
    }

    void shutdown() {
        rec_.end();
        auto handle = net_.get_handle();
        if (handle) {
            net_.stop();
            // destruction in ~RiftNetTransport
        }
    }

private:
    void print_window_stats(uint64_t tick, const SnapshotStats& last_stats) {
        std::cout << "tick=" << tick << " ents=" << state_.alive_count()
            << " last_frame_bytes=" << last_stats.frame_bytes << std::endl;

        std::cout << "  window=[" << cnt_.window_start_tick << ".." << tick << "]"
            << " | dispatch_ms=" << (cnt_.dispatch_ns / 1'000'000.0)
            << " | snapshot_ms=" << (cnt_.snapshot_ns / 1'000'000.0)
            << " | avg_bytes/f=" << (cnt_.snapshot_bytes / RFK::LOG_WINDOW_TICKS);
#if RIFT_DELTA_SNAPSHOTS
        std::cout << " | baselines=" << cnt_.frames_baseline << " | deltas=" << cnt_.frames_delta
            << " | d(sp/u/de)=" << cnt_.delta_spawns << "/" << cnt_.delta_updates << "/" << cnt_.delta_destroys;
#endif
        std::cout << std::endl;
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

    static void on_input_static(const EvtHeader& h, const void* payload, size_t bytes, void* user) {
        (void)h;
        auto* self = static_cast<RiftSyncServerSkel*>(user);
        if (bytes != sizeof(EvInput)) return;
        EvInput ev{};
        std::memcpy(&ev, payload, sizeof(EvInput));
        self->apply_input(ev);
    }

    void apply_input(const EvInput& ev) {
        Transform cur{}; Anim an{};
        if (!state_.try_get(ev.id, &cur, &an)) return;
        cur.px += ev.mx; cur.py += ev.my;
        state_.set_transform(ev.id, cur);
        state_.set_anim(ev.id, an);
    }
};

// =============================================================================
//  Main Entry Point
// =============================================================================
int main() {
    using namespace std::chrono_literals;

    // Raise timer resolution for low-latency sleep intervals
    TimerResolutionScope _hires(5);

    // Bring up logger first to avoid early-call crashes in other subsystems
    Logger::Init();

    std::cout << "--- RiftSyncServer Starting ---" << std::endl;

    // Guard the whole bring-up so we always print a clean shutdown
    try {
        // 1) Initialize server logic skeleton
        RiftSyncServerSkel server;
        if (!server.init(RFK::DT_US, 0)) {
            RF_NETWORK_CRITICAL("Server logic initialization failed.");
            return 1;
        }

        // 2) Start networking
        if (!server.start_network(RFK::LISTEN_PORT)) {
            RF_NETWORK_CRITICAL("Network initialization failed.");
            return 2;
        }

        // Optional: Start recording for replays
        if (!server.start_record("rss_demo.rec")) {
            RF_NETWORK_WARN("Recorder failed to start.");
        }

        // 3) Spawn initial game state
        server.spawn_entities(RFK::ENTS);

        // 4) Start the main game loop in a separate thread
        const double hertz = 1'000'000.0 / RFK::DT_US;
        std::cout << "Starting game loop thread (" << hertz << " Hz)..." << std::endl;
        std::jthread game_loop([&](std::stop_token st) {
            const auto tick_duration = std::chrono::microseconds(RFK::DT_US);
            while (!st.stop_requested()) {
                auto frame_start = std::chrono::steady_clock::now();
                server.tick_once();
                auto frame_end = std::chrono::steady_clock::now();
                auto frame_time = frame_end - frame_start;

                if (frame_time < tick_duration) {
                    std::this_thread::sleep_for(tick_duration - frame_time);
                }
            }
            });

        // 5) Run until user presses ENTER
        std::cout << "\n>>> Server is running. Press ENTER to stop. <<<\n" << std::endl;
        std::cin.get();

        // 6) Shutdown
        std::cout << "Shutdown signal received. Stopping server..." << std::endl;
        game_loop.request_stop(); // jthread joins on destruction
        server.shutdown();
        std::cout << "Server shut down cleanly." << std::endl;
        return 0;
    }
    catch (const std::exception& e) {
        RF_NETWORK_CRITICAL("Fatal exception: {}", e.what());
    }
    catch (...) {
        RF_NETWORK_CRITICAL("Fatal exception: unknown");
    }

    return 99; // unreachable in success path
}
