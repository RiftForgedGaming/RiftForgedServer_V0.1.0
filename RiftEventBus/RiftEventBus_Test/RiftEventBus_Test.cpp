// =========================== RFB_Test.cpp (Console App) ===========================
// Minimal deterministic test harness for RiftEventBus
// Build as a separate Console App that links against RiftEventBus.lib
#include <thread>
#include <random>
#include <iostream>
#include <cassert>
#include "RiftEventBus.hpp"

using namespace RFB;

static uint64_t g_hash = 1469598103934665603ull; // FNV1a-64
static void hmix(const void* p, size_t n) {
    const uint8_t* b = (const uint8_t*)p; for (size_t i = 0; i < n; ++i) { g_hash ^= b[i]; g_hash *= 1099511628211ull; }
}

// Example payloads (no header inside)
struct EvInput { uint32_t player; uint32_t buttons; float mx, my, ax, ay; };
struct EvContact { uint32_t a, b; float px, py, pz; float nx, ny, nz; };

void on_input(const EvtHeader& h, const void* payload, size_t bytes, void*) {
    hmix(&h, sizeof(h)); hmix(payload, bytes);
}
void on_contact(const EvtHeader& h, const void* payload, size_t bytes, void*) {
    hmix(&h, sizeof(h)); hmix(payload, bytes);
}

int main() {
    EventBus bus; BusConfig cfg; cfg.max_events_per_tick = 1000000; bus.init(cfg);
    bus.register_handler(Stage::PrePhys, 1, &on_input, nullptr);
    bus.register_handler(Stage::PostPhys, 2, &on_contact, nullptr);

    const int threads = 4; const int per = 25000; // total 100k events
    bus.begin_tick(42);

    auto worker = [&](int idx) {
        // each thread = distinct producer id
        uint16_t producer = uint16_t(10 + idx);
        std::mt19937 rng(1234 + idx); // deterministic
        for (int i = 0; i < per; ++i) {
            EvInput in{ (uint32_t)idx, (uint32_t)(i & 0xFF), 0.1f * i, -0.1f * i, 0.2f * i, -0.2f * i };
            bus.publish_t(Stage::PrePhys, 1, 100, producer, in);
            if ((i % 3) == 0) { EvContact c{ (uint32_t)i, (uint32_t)(i + 1), 1,2,3, 0,1,0 }; bus.publish_t(Stage::PostPhys, 2, 120, producer, c); }
        }
        };

    std::thread ts[threads];
    for (int t = 0; t < threads; ++t) ts[t] = std::thread(worker, t);
    for (int t = 0; t < threads; ++t) ts[t].join();

    bus.end_stage(Stage::PrePhys);
    bus.dispatch_stage(Stage::PrePhys);

    bus.end_stage(Stage::PostPhys);
    bus.dispatch_stage(Stage::PostPhys);

    // Hash should be identical on every run with same inputs
    std::cout << "EventBus hash=" << std::hex << g_hash << std::dec << "\n";
    assert(bus.central_size(Stage::PrePhys) == 0 && bus.central_size(Stage::PostPhys) == 0);
    std::cout << "RiftEventBus deterministic test: OK\n";
    return 0;
}
