// =========================== RiftEventBus.hpp ===========================
#pragma once
#include <cstdint>
#include <cstddef>
#include <vector>
#include <functional>

namespace RFB {

    // Staged, deterministic event bus
    // Publish from any thread (TLS buffers). Deterministic merge @ stage boundary.

    enum class Stage : uint8_t { PrePhys = 0, Phys = 1, PostPhys = 2, Gameplay = 3, Snapshot = 4, Egress = 5, COUNT };

    // Every event on the bus is tagged with this header (the bus fills it in)
    struct EvtHeader {
        uint64_t tick;
        Stage    stage;
        uint16_t priority;   // lower first
        uint16_t producer;   // static per module/thread
        uint32_t seq;        // per-producer sequence
        uint16_t type;       // small integer identifier you define
    };

    // Handler signature: called during dispatch. 'payload' points to your struct bytes.
    using HandlerFn = void(*)(const EvtHeader& h, const void* payload, size_t bytes, void* user);

    struct HandlerReg { HandlerFn fn = nullptr; void* user = nullptr; };

    struct BusConfig {
        uint32_t max_events_per_tick = 200000; // safety cap; drop lowest priority beyond this
    };

    class EventBus {
    public:
        EventBus() = default;
        void init(const BusConfig& cfg);

        // Register a handler for a (stage,type) pair
        void register_handler(Stage s, uint16_t type, HandlerFn fn, void* user);

        // Begin a new tick; clears internal central queues
        void begin_tick(uint64_t tick);

        // TLS publish of a typed payload (bytes copied). Returns false if cap would be exceeded.
        bool publish(Stage s, uint16_t type, uint16_t priority, uint16_t producer, const void* payload, size_t bytes);

        template <typename T>
        bool publish_t(Stage s, uint16_t type, uint16_t priority, uint16_t producer, const T& obj) {
            return publish(s, type, priority, producer, &obj, sizeof(T));
        }

        // Merge all TLS queues for a stage into the central queue in deterministic order.
        void end_stage(Stage s);

        // Dispatch all events for a stage in order; then clear the stage queue.
        void dispatch_stage(Stage s);

        // Clear all state for this tick
        void clear_tick();

        // For testing/metrics
        uint64_t current_tick() const { return current_tick_; }
        size_t   central_size(Stage s) const;

    private:
        struct Rec {
            EvtHeader h;
            std::vector<uint8_t> bytes; // typed payload
        };

        struct TLSQueues {
            std::vector<Rec> q[(int)Stage::COUNT];
            uint32_t         seq = 0; // per-producer sequence
            uint16_t         producer = 0;
        };

        TLSQueues* get_tls(uint16_t producer);

        // Global list of TLSQueues for merge
        std::vector<TLSQueues*> publishers_; // guarded by mutex
        void add_publisher(TLSQueues* p);

        // central per-stage queues for current tick
        std::vector<Rec> central_[(int)Stage::COUNT];

        BusConfig cfg_{};
        uint64_t  current_tick_ = 0;
    };

} // namespace RFB

