#pragma once

#include <winsock2.h>
#include <mswsock.h>
#include <vector>
#include <memory>
#include <functional>
#include <atomic>


namespace RiftNet {
    struct ClientEndpoint {
        sockaddr_storage addr{};
        int addrlen{ 0 };
        void* crypto_ctx{ nullptr };
    };
    class TxEngine;
    using EncryptFn = std::function<size_t(const uint8_t*, size_t, uint8_t*, size_t,
        const ClientEndpoint*, uint64_t)>;
}

struct ServerImpl {
    SOCKET sock{ INVALID_SOCKET };
    HANDLE iocp{ nullptr };
    std::vector<RiftNet::ClientEndpoint> clients;

    std::unique_ptr<RiftNet::TxEngine> tx;
    RiftNet::EncryptFn encrypt_fn;


    // … your existing config/state fields …
};
