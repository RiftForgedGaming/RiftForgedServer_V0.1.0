#pragma once
#include <cstdint>
#include <vector>
#include <memory>
#include <functional>
#include <atomic>

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <mswsock.h>
#include <ws2tcpip.h>

// Include TxEngine public types (EndpointView, EncryptByIdFn)
#include "../../transport/txengine/TxEngine.hpp"

struct ServerImpl {
    SOCKET sock{ INVALID_SOCKET };
    HANDLE iocp{ nullptr };

    // Keep a lightweight list of endpoints to broadcast to
    std::vector<RiftNet::EndpointView> clients;

    std::unique_ptr<RiftNet::TxEngine> tx;

    // Encryption/compression callback by connection id
    // No parameter names — avoids SAL macro collisions
    using EncryptByIdFn = std::function<std::size_t(
        const std::uint8_t*, std::size_t, std::uint8_t*, std::size_t,
        std::uint64_t, std::uint64_t)>;

    EncryptByIdFn encrypt_fn;
};
