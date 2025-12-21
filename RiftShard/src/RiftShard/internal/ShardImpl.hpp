// File: RiftShard/src/internal/ShardImpl.hpp

#pragma once
#include <cstdint>
#include <functional>
#include <unordered_map>
#include <vector>

// Pull in the public facade (declares rshard::RiftShard, Config, ConnId, etc.)
#include "../../../include/RiftShard/RiftShard.hpp"

namespace rshard {

    // Forward only; we don't need the full type (we'll store a pointer).
    struct DbBridge;

    struct RiftShard::Impl {
    public:
        // same signatures you implemented in ShardImpl.cpp
        bool init(const Config& cfg,
            SendFn send,
            ActiveConnsFn listActive,
            const DbBridge& db);

        void on_connect(ConnId);
        void on_disconnect(ConnId);
        void on_packet(ConnId c, const uint8_t* data, uint32_t n);
        void tick();
        void set_conn_identity(ConnId c, uint64_t userId, uint64_t charId);
        void shutdown();

    private:
        // minimal state for Phase 1
        uint32_t dt_us_{ 5555 };
        uint16_t snap_hz_{ 30 };

        SendFn        send_;
        ActiveConnsFn listActive_;

        // store a pointer so we don't need DbBridge's full definition here
        DbBridge db_{};

        std::unordered_map<ConnId, uint64_t> conn2user_;
        std::unordered_map<ConnId, uint64_t> conn2char_;
    };

} // namespace rshard
