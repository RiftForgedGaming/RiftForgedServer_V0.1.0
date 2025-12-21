// File: RiftNetTransport/include/RiftNetTransport/rnt_trasnport.hpp
// THIS FILE IS FOR SERVER TRANSPORT ONLY

#include <regex>
#include <mutex>
#include <unordered_set>

// === Transport (RiftNet C-API) ===
#include "include/RiftNet/RiftServer.hpp"
#include "include/riftnet/RiftCommon.hpp"

class RiftNetTransport {
public:
    using ConnId = uint32_t;
    RiftNetTransport() = default;
    ~RiftNetTransport() {
        // Stop TX thread first (it may be waiting on cv)
        tx_thread_.request_stop();
        { std::lock_guard<std::mutex> lk(tx_mtx_); }
        tx_cv_.notify_all();
        if (server_) { rift_server_stop(server_); rift_server_destroy(server_); }
    }

    bool init(uint16_t listen_port) {
        const char* bind_addrs[] = { "0.0.0.0" };
        for (const char* addr : bind_addrs) {
            uint16_t port = listen_port;
            for (int attempt = 0; attempt < 16; ++attempt) {
                RiftServerConfig cfg{}; cfg.host_address = addr; cfg.port = port;
                cfg.event_callback = &RiftNetTransport::on_event_trampoline; cfg.user_data = this;
                server_ = rift_server_create(&cfg);
                if (!server_) { std::cerr << "RiftNet: rift_server_create failed for " << addr << ":" << port << "\n"; return false; }
                const RiftResult rr = rift_server_start(server_);
                if (rr == RIFT_SUCCESS) {
                    std::cout << "RiftNet: listening on " << addr << ":" << port << "\n";
                    tx_thread_ = std::jthread([this](std::stop_token st) { tx_loop(st); });
                    return true;
                }
                std::cerr << "RiftNet: start failed (code=" << (int)rr << ") on " << addr << ":" << port << ", retrying...\n";
                rift_server_destroy(server_); server_ = nullptr; ++port;
            }
        }
        std::cerr << "RiftNet: ERROR — unable to bind/start after retries.\n";
        return false;
    }

    struct Packet { ConnId conn; bool resolved; std::vector<uint8_t> bytes; };
    struct ConnEvent { enum Type { Connect, Disconnect } type; ConnId conn; };

    void drain_packets(std::vector<Packet>& out) { std::lock_guard<std::mutex> lk(inbox_mtx_); out.swap(inbox_); }
    void drain_conn_events(std::vector<ConnEvent>& o) { std::lock_guard<std::mutex> lk(conn_mtx_);  o.swap(conn_events_); }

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

    // ---- AOI snapshot paths ----
    void get_active_conns(std::vector<ConnId>& out) {
        std::lock_guard<std::mutex> lk(conn_mtx_);
        out.assign(conns_active_.begin(), conns_active_.end());
    }

    void send_snapshot_broadcast(const std::vector<uint8_t>& frame) {
        if (!server_ || frame.empty()) return;
        {
            std::lock_guard<std::mutex> lk(tx_mtx_);
            while (txq_.size() >= 2) txq_.pop_front();
            txq_.push_back(TxItem::Broadcast(frame));
        }
        tx_cv_.notify_one();
    }

    void send_snapshot_to(ConnId conn, const std::vector<uint8_t>& frame) {
        if (!server_ || frame.empty() || conn == 0) return;
        {
            std::lock_guard<std::mutex> lk(tx_mtx_);
            while (txq_.size() >= 4) txq_.pop_front(); // small lossy queue
            txq_.push_back(TxItem::Unicast(conn, frame));
        }
        tx_cv_.notify_one();
    }

    size_t frames_sent() const { return frames_sent_; }
    size_t bytes_sent()  const { return bytes_sent_; }

private:
    struct TxItem {
        enum class Type { Broadcast, Unicast } type;
        ConnId conn{ 0 };
        std::vector<uint8_t> frame;
        static TxItem Broadcast(const std::vector<uint8_t>& f) { TxItem i; i.type = Type::Broadcast; i.frame = f; return i; }
        static TxItem Unicast(ConnId c, const std::vector<uint8_t>& f) { TxItem i; i.type = Type::Unicast; i.conn = c; i.frame = f; return i; }
    };
    std::deque<TxItem> txq_;

    void tx_loop(std::stop_token st) {
        for (;;) {
            TxItem item;
            {
                std::unique_lock<std::mutex> lk(tx_mtx_);
                tx_cv_.wait(lk, [&] { return !txq_.empty() || st.stop_requested(); });
                if (st.stop_requested() && txq_.empty()) break;
                item = std::move(txq_.front());
                txq_.pop_front();
            }
            if (!server_ || item.frame.empty()) continue;

            if (item.type == TxItem::Type::Broadcast) {
                rift_server_broadcast(server_, item.frame.data(), (uint32_t)item.frame.size());
                std::lock_guard<std::mutex> lock(conn_mtx_);
                frames_sent_ += conns_active_.size();
                bytes_sent_ += item.frame.size() * conns_active_.size();
            }
            else {
                RiftClientId raw{};
                {
                    std::lock_guard<std::mutex> lk(map_mtx_);
                    auto it = conn2raw_.find(item.conn);
                    if (it == conn2raw_.end()) continue;
                    raw = it->second;
                }
                rift_server_send(server_, raw, item.frame.data(), (uint32_t)item.frame.size());
                frames_sent_ += 1;
                bytes_sent_ += item.frame.size();
            }
        }
    }

    static void on_event_trampoline(const RiftEvent* ev, void* user) {
        auto* self = static_cast<RiftNetTransport*>(user); if (!self || !ev) return; self->on_event(ev);
    }

    ConnId stable_from_raw(RiftClientId raw, bool& resolved) {
        std::lock_guard<std::mutex> lk(map_mtx_);
        auto it = raw2conn_.find(raw);
        if (it != raw2conn_.end()) { resolved = true; return it->second; }
#if DEV_SINGLE_CLIENT_FALLBACK
        if (conns_active_.size() == 1) { resolved = false; return *conns_active_.begin(); }
#endif
        resolved = false; return 0;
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
            ConnId cid = stable_from_raw(ev->data.packet.sender_id, resolved);
#if DEV_SINGLE_CLIENT_FALLBACK && LOG_UNKNOWN_RAW_ONCE
            if (!resolved && cid && !warned_fallback_) {
                warned_fallback_ = true;
                std::cout << "[warn] raw client handle unmapped; attributing packets to the only live connection (dev fallback).\n";
            }
#endif
            if (!cid) return;

            std::lock_guard<std::mutex> lk(inbox_mtx_);
            inbox_.push_back(Packet{ cid, resolved, std::vector<uint8_t>(p.data, p.data + p.size) });
            break;
        }
        default: break;
        }
    }

private:
    RiftServerHandle server_ = nullptr;

    // TX worker
    std::jthread tx_thread_;
    std::mutex tx_mtx_;
    std::condition_variable tx_cv_;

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
// ===== Projectiles: collision groups/masks =====
enum : short {
    COL_STATIC = 1 << 0,
    COL_CHARACTER = 1 << 1,
    COL_PROJECTILE = 1 << 2,
    COL_TERRAIN = 1 << 3,
    COL_MISC = 1 << 4,
};