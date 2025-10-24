#include "pch.h"
#include "../../../include/RiftNet/RiftCommon.hpp"
#include "../../../include/RiftNet/RiftServer.hpp"
#include "ServerImpl.hpp"
#include "../../transport/txengine/TxEngine.hpp"
#include <ws2tcpip.h>
#include <cstring>

// Simple encryptor (copy-through). Replace with real AEAD.
static std::size_t rf_encrypt_noop(const std::uint8_t* in, std::size_t n,
    std::uint8_t* out, std::size_t cap,
    std::uint64_t /*conn_id*/, std::uint64_t /*tick*/) {
    if (n > cap) return 0;
    std::memcpy(out, in, n);
    return n;
}

RiftResult server_start_platform_impl(RiftServerHandle s) {
    auto* impl = reinterpret_cast<ServerImpl*>(s);

    impl->sock = WSASocketW(AF_INET, SOCK_DGRAM, IPPROTO_UDP, nullptr, 0, WSA_FLAG_OVERLAPPED);
    if (impl->sock == INVALID_SOCKET) return RIFT_ERROR_SOCKET_BIND_FAILED;

    // ... bind code ...

    impl->iocp = CreateIoCompletionPort((HANDLE)impl->sock, NULL, 0, 0);
    if (!impl->iocp) return RIFT_ERROR_IOCP_CREATION_FAILED;

    impl->encrypt_fn = &rf_encrypt_noop;

    // Construct TxEngine with id-based encrypt fn
    impl->tx = std::make_unique<RiftNet::TxEngine>(
        impl->sock, impl->iocp,
        RiftNet::EncryptByIdFn(impl->encrypt_fn)
    );

    return RIFT_SUCCESS;
}

void server_broadcast_platform_impl(RiftServerHandle s, const void* bytes, uint32_t len) {
    auto* impl = reinterpret_cast<ServerImpl*>(s);
    if (!impl || !bytes || len == 0 || !impl->tx) return;

    // Ensure cids exist (compute if not already set)
    for (auto& v : impl->clients) {
        if (v.cid == 0) {
            v.cid = RiftNet::TxEngine::derive_conn_id(v.addr, v.addrlen);
        }
    }

    impl->tx->enqueue_broadcast(static_cast<const std::uint8_t*>(bytes), len,
        impl->clients, /*tick*/0);
}
