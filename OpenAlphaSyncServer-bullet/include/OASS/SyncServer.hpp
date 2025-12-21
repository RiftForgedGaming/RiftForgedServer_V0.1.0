#pragma once
#include <cstdint>
#include <unordered_map>
#include <vector>
#include <mutex>

#include "include/RiftShared/Ids.hpp"
#include "include/RiftShard-bullet/ShardWorld.hpp"

// RiftNet C API
#include "include/RiftNet/RiftCommon.hpp"
#include "include/RiftNet/RiftServer.hpp"
#include "utilities/logger/Logger.hpp"

namespace oa {

    struct ServerConfig {
        std::uint16_t listenPort = 27015;
        std::uint32_t tickHz = 60;
        std::uint32_t snapshotHz = 20;
        const char* hostAddress = "0.0.0.0";
    };

    class SyncServer {
    public:
        bool init(const ServerConfig& cfg);
        void run();
        void shutdown();

    private:
        void tickOnce();
        void pumpNetwork();
        void sendSnapshots();

        void onClientConnected(RiftClientId cid);
        void onClientDisconnected(RiftClientId cid);
        void onPacket(RiftClientId cid, const std::uint8_t* data, std::size_t size);

        // RiftNet callback thunk
        static void RiftNetEventThunk(const RiftEvent* ev, void* user);

        // Event queues (written by RiftNet thread, drained by tick thread)
        struct InPkt { RiftClientId cid; std::vector<std::uint8_t> bytes; };
        std::mutex qMtx_;
        std::vector<RiftClientId> qConnect_;
        std::vector<RiftClientId> qDisconnect_;
        std::vector<InPkt>        qPackets_;

        ServerConfig cfg_{};
        bool running_ = false;

        rshard::ShardWorld shard_;

        // RiftNet
        RiftServerHandle net_ = nullptr;

        // Connection identity layers
        std::unordered_map<RiftClientId, RF::ConnID> client2conn_;
        std::unordered_map<RF::ConnID, RiftClientId> conn2client_;
        RF::ConnID nextConn_ = 1;

        // conn -> net eid (what ShardWorld uses)
        std::unordered_map<RF::ConnID, RF::NetEntityID> conn2eid_;
        // net eid -> conn
        std::unordered_map<RF::NetEntityID, RF::ConnID> eid2conn_;

        // Timing
        std::uint64_t tickIndex_ = 0;
    };

} // namespace oa
