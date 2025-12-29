// File: RiftForged_Alpha/src/ClientTransport.cpp
#include "include/RiftForged_Alpha/ClientTransport.hpp"

// RiftNet C API (use your real include paths/names)
#include "include/RiftNet/RiftClient.hpp"
#include "include/RiftNet/RiftCommon.hpp"

#include <deque>
#include <mutex>
#include <cstring>

namespace RFAlpha::Net {

    struct ClientTransport::Impl {
        RiftClientHandle client{ nullptr };

        mutable std::mutex m;
        std::deque<ConnEvent> evq;
        std::deque<Packet>    pkq;

        ConnId conn{ 1 };          // deterministic synthetic conn id for “the server”
        bool connected{ false };
        bool connect_initiated{ false };

        static void on_event_thunk(const RiftEvent* e, void* user) {
            if (!e || !user) return;
            static_cast<Impl*>(user)->on_event(*e);
        }

        void on_event(const RiftEvent& e) {
            std::lock_guard<std::mutex> g(m);

            switch (e.type) {
            case RIFT_EVENT_CLIENT_CONNECTED: {
                connected = true;
                evq.push_back(ConnEvent{ ConnEvent::Type::Connected, conn, 0 });
            } break;

            case RIFT_EVENT_CLIENT_DISCONNECTED: {
                connected = false;
                evq.push_back(ConnEvent{ ConnEvent::Type::Disconnected, conn, 0 });
            } break;

            case RIFT_EVENT_PACKET_RECEIVED: {
                const RiftPacket& rp = e.data.packet;

                Packet p{};
                p.conn = conn;

                if (rp.data && rp.size) {
                    p.bytes.resize(rp.size);
                    std::memcpy(p.bytes.data(), rp.data, rp.size);
                }

                // If RiftNet owns the memory, release after copy.
                if (rp.owned_handle) {
                    rift_packet_release(rp.owned_handle);
                }

                pkq.push_back(std::move(p));
            } break;

            default:
                // ignore server-only events on client
                break;
            }
        }
    };

    ClientTransport::ClientTransport() : impl_(std::make_unique<Impl>()) {}
    ClientTransport::~ClientTransport() { shutdown(); }

    bool ClientTransport::init(const char* host, std::uint16_t port)
    {
        shutdown();

        RiftClientConfig cfg{};
        cfg.event_callback = &Impl::on_event_thunk;
        cfg.user_data = impl_.get();

        impl_->client = rift_client_create(&cfg);
        if (!impl_->client) {
            std::lock_guard<std::mutex> g(impl_->m);
            impl_->evq.push_back(ConnEvent{ ConnEvent::Type::ConnectFailed, 0u, (std::int32_t)RIFT_ERROR_GENERIC });
            return false;
        }

        const RiftResult rc = rift_client_connect(impl_->client, host, port);
        impl_->connect_initiated = (rc == RIFT_SUCCESS);

        if (!impl_->connect_initiated) {
            std::lock_guard<std::mutex> g(impl_->m);
            impl_->evq.push_back(ConnEvent{ ConnEvent::Type::ConnectFailed, 0u, (std::int32_t)rc });
            return false;
        }

        return true;
    }

    void ClientTransport::shutdown()
    {
        if (!impl_) return;

        if (impl_->client) {
            rift_client_disconnect(impl_->client);
            rift_client_destroy(impl_->client);
            impl_->client = nullptr;
        }

        {
            std::lock_guard<std::mutex> g(impl_->m);
            impl_->evq.clear();
            impl_->pkq.clear();
        }

        impl_->connected = false;
        impl_->connect_initiated = false;
    }

    void ClientTransport::pump(std::uint32_t max_millis)
    {
        if (impl_ && impl_->client) {
            (void)rift_client_poll(impl_->client, max_millis);
        }
    }

    void ClientTransport::drain_conn_events(std::vector<ConnEvent>& out)
    {
        out.clear();
        std::lock_guard<std::mutex> g(impl_->m);
        out.reserve(impl_->evq.size());
        while (!impl_->evq.empty()) {
            out.push_back(std::move(impl_->evq.front()));
            impl_->evq.pop_front();
        }
    }

    void ClientTransport::drain_packets(std::vector<Packet>& out)
    {
        out.clear();
        std::lock_guard<std::mutex> g(impl_->m);
        out.reserve(impl_->pkq.size());
        while (!impl_->pkq.empty()) {
            out.push_back(std::move(impl_->pkq.front()));
            impl_->pkq.pop_front();
        }
    }

    bool ClientTransport::send(ConnId /*conn*/, const std::vector<std::uint8_t>& bytes)
    {
        if (!impl_ || !impl_->client || bytes.empty()) return false;
        const RiftResult rc = rift_client_send(impl_->client, bytes.data(), bytes.size());
        return rc == RIFT_SUCCESS;
    }

    bool ClientTransport::send_fast(ConnId conn, const std::vector<std::uint8_t>& bytes)
    {
        // No fast lane in current RiftNet C API. Same as send().
        return send(conn, bytes);
    }

    bool ClientTransport::is_connected() const
    {
        return impl_ ? impl_->connected : false;
    }

    ConnId ClientTransport::conn_id() const
    {
        return impl_ ? impl_->conn : 0u;
    }

} // namespace RFAlpha::Net
