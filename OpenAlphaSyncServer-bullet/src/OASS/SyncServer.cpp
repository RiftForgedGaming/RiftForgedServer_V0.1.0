#include "../../include/OASS/SyncServer.hpp"

#include <chrono>
#include <thread>
#include <cstdio>
#include <cstring>

namespace oa {

    void SyncServer::RiftNetEventThunk(const RiftEvent* ev, void* user) {
        if (!ev || !user) return;
        auto* self = static_cast<SyncServer*>(user);

        // IMPORTANT: RiftNet packet bytes are borrowed. Copy if we queue.
        switch (ev->type) {
        case RIFT_EVENT_CLIENT_CONNECTED: {
            std::lock_guard<std::mutex> l(self->qMtx_);
            self->qConnect_.push_back(ev->data.client_id);
        } break;

        case RIFT_EVENT_CLIENT_DISCONNECTED: {
            std::lock_guard<std::mutex> l(self->qMtx_);
            self->qDisconnect_.push_back(ev->data.client_id);
        } break;

        case RIFT_EVENT_PACKET_RECEIVED: {
            InPkt pkt;
            pkt.cid = ev->data.packet.sender_id;
            pkt.bytes.assign(ev->data.packet.data, ev->data.packet.data + ev->data.packet.size);

            std::lock_guard<std::mutex> l(self->qMtx_);
            self->qPackets_.push_back(std::move(pkt));
        } break;

        default: break;
        }
    }

    bool SyncServer::init(const ServerConfig& cfg) {
        cfg_ = cfg;

        RiftServerConfig ncfg{};
        ncfg.host_address = cfg_.hostAddress ? cfg_.hostAddress : "0.0.0.0";
        ncfg.port = cfg_.listenPort;
        ncfg.event_callback = &SyncServer::RiftNetEventThunk;
        ncfg.user_data = this;

        net_ = rift_server_create(&ncfg);
        if (!net_) {
            std::printf("[AlphaServer] rift_server_create failed\n");
            return false;
        }

        const RiftResult r = rift_server_start(net_);
        if (r != RIFT_SUCCESS) {
            std::printf("[AlphaServer] rift_server_start failed: %d\n", (int)r);
            rift_server_destroy(net_);
            net_ = nullptr;
            return false;
        }

        running_ = true;
        std::printf("[AlphaServer] Listening on %s:%u (tick=%uHz snapshot=%uHz)\n",
            ncfg.host_address, (unsigned)ncfg.port, cfg_.tickHz, cfg_.snapshotHz);

        // If ShardWorld needs init/config, do it here.
        // shard_.init(...);

        return true;
    }

    void SyncServer::shutdown() {
        running_ = false;

        if (net_) {
            rift_server_stop(net_);
            rift_server_destroy(net_);
            net_ = nullptr;
        }

        // Clear queues + mappings
        {
            std::lock_guard<std::mutex> l(qMtx_);
            qConnect_.clear();
            qDisconnect_.clear();
            qPackets_.clear();
        }

        client2conn_.clear();
        conn2client_.clear();
        conn2eid_.clear();
        eid2conn_.clear();

        std::printf("[AlphaServer] Shutdown.\n");
    }

    void SyncServer::run() {
        using clock = std::chrono::steady_clock;

        const auto tickDt = std::chrono::duration<double>(1.0 / (double)cfg_.tickHz);
        auto nextTick = clock::now();

        while (running_) {
            auto now = clock::now();
            if (now < nextTick) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
                continue;
            }

            tickOnce();
            nextTick += std::chrono::duration_cast<clock::duration>(tickDt);
        }
    }

    void SyncServer::tickOnce() {
        ++tickIndex_;

        pumpNetwork();

        // ---- SIM STEP ----
        // If ShardWorld has a step(dt) call:
        // shard_.step(1.0f / (float)cfg_.tickHz);

        // ---- SNAPSHOTS ----
        const std::uint64_t snapEvery = (cfg_.snapshotHz == 0) ? UINT64_MAX : (cfg_.tickHz / cfg_.snapshotHz);
        if (cfg_.snapshotHz != 0 && snapEvery != 0 && (tickIndex_ % snapEvery) == 0) {
            sendSnapshots();
        }
    }

    void SyncServer::pumpNetwork() {
        std::vector<RiftClientId> connects;
        std::vector<RiftClientId> disconnects;
        std::vector<InPkt> pkts;

        {
            std::lock_guard<std::mutex> l(qMtx_);
            connects.swap(qConnect_);
            disconnects.swap(qDisconnect_);
            pkts.swap(qPackets_);
        }

        for (auto cid : connects) onClientConnected(cid);
        for (auto cid : disconnects) onClientDisconnected(cid);

        for (auto& p : pkts) {
            onPacket(p.cid, p.bytes.data(), p.bytes.size());
        }
    }

    void SyncServer::onClientConnected(RiftClientId cid) {
        // Assign server-side ConnID
        const RF::ConnID conn = nextConn_++;

        client2conn_[cid] = conn;
        conn2client_[conn] = cid;

        // === SPAWN ===
        // Replace this with your real ShardWorld spawn call.
        // Example idea: eid = shard_.spawnPlayer(conn);
        RF::NetEntityID eid = (RF::NetEntityID)conn; // placeholder stable mapping

        conn2eid_[conn] = eid;
        eid2conn_[eid] = conn;

        std::printf("[AlphaServer] CONNECT cid=%llu conn=%u eid=%u\n",
            (unsigned long long)cid, (unsigned)conn, (unsigned)eid);
    }

    void SyncServer::onClientDisconnected(RiftClientId cid) {
        auto it = client2conn_.find(cid);
        if (it == client2conn_.end()) return;

        const RF::ConnID conn = it->second;
        client2conn_.erase(it);
        conn2client_.erase(conn);

        auto itE = conn2eid_.find(conn);
        if (itE != conn2eid_.end()) {
            const RF::NetEntityID eid = itE->second;
            conn2eid_.erase(itE);
            eid2conn_.erase(eid);

            // === DESPAWN ===
            // shard_.despawn(eid);

            std::printf("[AlphaServer] DISCONNECT cid=%llu conn=%u eid=%u\n",
                (unsigned long long)cid, (unsigned)conn, (unsigned)eid);
        }
    }

    void SyncServer::onPacket(RiftClientId cid, const std::uint8_t* data, std::size_t size) {
        auto it = client2conn_.find(cid);
        if (it == client2conn_.end()) return;

        const RF::ConnID conn = it->second;

        // === APPLY INPUT / HANDLE PACKET ===
        // For alpha: just log + optional echo. Hook RiftHandler decode here later.
        (void)conn;

        // Example: treat first byte as "kind"
        if (size > 0) {
            const uint8_t kind = data[0];
            if (kind == 0x01) {
                // movement input, etc.
            }
        }

        // Quick sanity echo back (optional):
        // rift_server_send_unreliable(net_, cid, data, size);
    }

    void SyncServer::sendSnapshots() {
        // === BUILD SNAPSHOT ===
        // You’ll likely build AOI-based snapshot per client later.
        // For now: send a tiny heartbeat snapshot with tickIndex.

        struct Snap {
            uint8_t  kind;      // 0xA0
            uint64_t tick;
        } s;

        s.kind = 0xA0;
        s.tick = tickIndex_;

        for (auto& [cid, conn] : client2conn_) {
            (void)conn;
            rift_server_send(net_, cid, (const uint8_t*)&s, sizeof(s));
        }
    }

} // namespace oa
