// File: RiftForged_Alpha/include/RiftForged_Alpha/ClientTransport.hpp
#pragma once

#include <cstdint>
#include <cstddef>
#include <vector>
#include <string>
#include <memory>

namespace RFAlpha::Net {

    using ConnId = std::uint32_t;

    struct Packet {
        ConnId conn{ 0 };
        std::vector<std::uint8_t> bytes;
    };

    struct ConnEvent {
        enum class Type : std::uint8_t {
            Connected,
            Disconnected,
            ConnectFailed
        };

        Type type{ Type::ConnectFailed };
        ConnId conn{ 0 };
        std::int32_t err{ 0 }; // 0 for success, else RiftResult cast
    };

    class ClientTransport final {
    public:
        ClientTransport();
        ~ClientTransport();

        ClientTransport(const ClientTransport&) = delete;
        ClientTransport& operator=(const ClientTransport&) = delete;

        bool init(const char* host, std::uint16_t port);
        void shutdown();

        // Call once per frame/tick to drive non-threaded clients (threaded client: no-op).
        void pump(std::uint32_t max_millis = 0);

        void drain_conn_events(std::vector<ConnEvent>& out);
        void drain_packets(std::vector<Packet>& out);

        // RiftNet currently has one send lane. send_fast maps to send.
        bool send(ConnId conn, const std::vector<std::uint8_t>& bytes);
        bool send_fast(ConnId conn, const std::vector<std::uint8_t>& bytes);

        bool is_connected() const;
        ConnId conn_id() const;

    private:
        struct Impl;
        std::unique_ptr<Impl> impl_;
    };

} // namespace RFAlpha::Net
