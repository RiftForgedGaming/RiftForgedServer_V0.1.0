#include "pch.h"
#include "../../../include/RiftNet/RiftCommon.hpp"   // <- defines RIFT_SUCCESS / RIFT_ERROR, maybe logging macros
#include "../../../include/RiftNet/RiftServer.hpp" // for RiftServerHandle etc.
#include "ServerImpl.hpp"
#include "../../transport/txengine/TxEngine.hpp"
#include <ws2tcpip.h>

// temp encryptor (no-op). Replace with libsodium AEAD later.
static size_t rf_encrypt_noop(const uint8_t* in, size_t n, uint8_t* out, size_t cap,
    const RiftNet::ClientEndpoint*, uint64_t) {
    if (n > cap) return 0; memcpy(out, in, n); return n;
}

RiftResult server_start_platform_impl(RiftServerHandle s) {
    auto* impl = reinterpret_cast<ServerImpl*>(s);

    impl->sock = WSASocketW(AF_INET, SOCK_DGRAM, IPPROTO_UDP, nullptr, 0, WSA_FLAG_OVERLAPPED);
    if (impl->sock == INVALID_SOCKET) return RIFT_ERROR_SOCKET_BIND_FAILED;

    // bind as you already do ...

    impl->iocp = CreateIoCompletionPort((HANDLE)impl->sock, NULL, 0, 0);
    if (!impl->iocp) return RIFT_ERROR_IOCP_CREATION_FAILED;

    impl->encrypt_fn = &rf_encrypt_noop;
    impl->tx = std::make_unique<RiftNet::TxEngine>(impl->sock, impl->iocp, impl->encrypt_fn);

    // kick your recv loop as before ...
    return RIFT_SUCCESS;
}

void server_broadcast_platform_impl(RiftServerHandle s, const void* bytes, uint32_t len) {
    auto* impl = reinterpret_cast<ServerImpl*>(s);
    if (!impl || !bytes || len == 0 || !impl->tx) return;
    impl->tx->enqueue_broadcast(static_cast<const uint8_t*>(bytes), len, impl->clients, /*tick*/0);
}
