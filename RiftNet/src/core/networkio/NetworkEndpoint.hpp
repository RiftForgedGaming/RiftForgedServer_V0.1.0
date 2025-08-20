#pragma once
#include <string>
#include <cstdint>
#include <cstring> // memset, memcpy

// Windows sockets
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#pragma comment(lib, "Ws2_32.lib")

namespace RiftNet {
    namespace Networking {

        struct NetworkEndpoint {
            std::string ipAddress;
            uint16_t    port{ 0 };
            int         family{ AF_UNSPEC }; // AF_INET / AF_INET6 / AF_UNSPEC

            NetworkEndpoint() = default;
            NetworkEndpoint(const std::string& ip, uint16_t p, int fam = AF_UNSPEC)
                : ipAddress(ip), port(p), family(fam) {
            }

            // Back-compat: construct from IPv4 sockaddr_in
            explicit NetworkEndpoint(const sockaddr_in& a) {
                char buf[INET_ADDRSTRLEN] = { 0 };
                inet_ntop(AF_INET, &a.sin_addr, buf, sizeof(buf));
                ipAddress = buf;
                port = ntohs(a.sin_port);
                family = AF_INET;
            }

            // Optional: construct from IPv6 sockaddr_in6
            explicit NetworkEndpoint(const sockaddr_in6& a6) {
                char buf[INET6_ADDRSTRLEN] = { 0 };
                inet_ntop(AF_INET6, &a6.sin6_addr, buf, sizeof(buf));
                ipAddress = buf;
                port = ntohs(a6.sin6_port);
                family = AF_INET6;
            }

            // Factory from generic sockaddr (v4 or v6)
            static NetworkEndpoint FromSockAddr(const sockaddr* sa, int /*len*/) {
                if (!sa) return NetworkEndpoint();
                if (sa->sa_family == AF_INET)  return NetworkEndpoint(*reinterpret_cast<const sockaddr_in*>(sa));
                if (sa->sa_family == AF_INET6) return NetworkEndpoint(*reinterpret_cast<const sockaddr_in6*>(sa));
                return NetworkEndpoint();
            }

            // ---- COMPAT: old IPv4-only helper (zero-arg) ----
            // Existing call sites expect: sockaddr_in sin = ep.ToSockAddr();
            sockaddr_in ToSockAddr() const {
                sockaddr_in a{};
                a.sin_family = AF_INET;
                a.sin_port = htons(port);
                inet_pton(AF_INET, ipAddress.c_str(), &a.sin_addr);
                return a;
            }

            // ---- Preferred: v4/v6 out-param helper ----
            // Use when you need generic sockaddr for WSASendTo.
            void ToSockAddr(sockaddr_storage& out, int& outlen) const {
                std::memset(&out, 0, sizeof(out));
                const bool looksV6 = (family == AF_INET6) ||
                    (family == AF_UNSPEC && ipAddress.find(':') != std::string::npos);
                if (looksV6) {
                    sockaddr_in6 a6{}; a6.sin6_family = AF_INET6; a6.sin6_port = htons(port);
                    inet_pton(AF_INET6, ipAddress.c_str(), &a6.sin6_addr);
                    std::memcpy(&out, &a6, sizeof(a6)); outlen = sizeof(a6);
                }
                else {
                    sockaddr_in a{}; a.sin_family = AF_INET; a.sin_port = htons(port);
                    inet_pton(AF_INET, ipAddress.c_str(), &a.sin_addr);
                    std::memcpy(&out, &a, sizeof(a)); outlen = sizeof(a);
                }
            }

            // Convenience: zero-arg returning storage
            sockaddr_storage ToSockAddrStorage() const {
                sockaddr_storage s{}; int n = 0; ToSockAddr(s, n); return s;
            }

            std::string ToString() const { return ipAddress + ":" + std::to_string(port); }

            bool operator==(const NetworkEndpoint& o) const {
                return port == o.port && family == o.family && ipAddress == o.ipAddress;
            }
            bool operator<(const NetworkEndpoint& o) const {
                if (family != o.family)       return family < o.family;
                if (ipAddress != o.ipAddress) return ipAddress < o.ipAddress;
                return port < o.port;
            }
        };

    }
} // namespace RiftNet::Networking
