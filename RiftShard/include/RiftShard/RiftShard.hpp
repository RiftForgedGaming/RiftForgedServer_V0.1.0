// File: RiftShard/include/RiftShard/RiftShard.hpp
#pragma once
#include <functional>
#include <string>
#include <cstdint>
#include <vector>
#include "Types.hpp"
#include "Config.hpp"

namespace rshard {

    // Callback signatures provided by RiftSyncServer (transport layer)
    using SendFn = std::function<void(ConnId, const uint8_t* data, uint32_t n)>;
    using ActiveConnsFn = std::function<void(std::vector<ConnId>& out)>;

    // Optional DB bridges the shard may call later (phase 3+)
    struct DbBridge {
        // All optional; leave null to keep logic on SyncServer side
        std::function<bool(int64_t userId, int64_t& outCharId)> getOrCreateCharacter;
        std::function<bool(int64_t charId, float& x, float& y, float& z, float& yaw)> getLastPose;
        std::function<void(int64_t charId, float x, float y, float z, float yaw)>    setLastPose;
    };

    class RiftShard {
    public:
        RiftShard() = default;
        ~RiftShard();

        RiftShard(const RiftShard&) = delete;
        RiftShard& operator=(const RiftShard&) = delete; 

        bool init(const Config& cfg,
            SendFn send,
            ActiveConnsFn listActiveConns,
            const DbBridge& db = {});

        void on_connect(ConnId c);                // called by SyncServer
        void on_disconnect(ConnId c);             // called by SyncServer

        // Post-gate bytes (i.e., only after hello/version/session are OK).
        void on_packet(ConnId c, const uint8_t* data, uint32_t n);

        // One simulation tick; may emit frames via SendFn.
        void tick();

        // Identity/cache for later persistence and inventory seeding
        void set_conn_identity(ConnId c, uint64_t userId, uint64_t charId);

        // Graceful shutdown (terrain/world teardown).
        void shutdown();

    private:
        struct Impl;              // pImpl
        Impl* d_ = nullptr;
    };

} // namespace rshard
