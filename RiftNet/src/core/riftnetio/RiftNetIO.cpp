#include "pch.h"
#include "RiftNetIO.hpp"
#include "../../../utilities/logger/Logger.hpp"
#include "../iocpmanager/IOCPManager.hpp"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <mswsock.h>
#include <mutex>
#include <vector>
#include <string>
#include <stdexcept>
#include <cstdio>

#pragma comment(lib, "Ws2_32.lib")
#if defined(_WIN32)
#include <winsock2.h>
#include <ws2tcpip.h>
struct WsaGuard {
    WsaGuard() { WSADATA w; WSAStartup(MAKEWORD(2, 2), &w); }
    ~WsaGuard() { WSACleanup(); }
} _wsaGuard;
#endif

using namespace RiftNet::Logging;
namespace RiftNet::Networking {

    // ────────────────────────── helpers ──────────────────────────
    static inline std::string wsa_err_str(DWORD code) {
        char* buf = nullptr;
        DWORD fl = FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS;
        FormatMessageA(fl, nullptr, code, MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT), (LPSTR)&buf, 0, nullptr);
        std::string s = buf ? buf : "<no message>";
        if (buf) LocalFree(buf);
        while (!s.empty() && (s.back() == '\r' || s.back() == '\n')) s.pop_back();
        return s;
    }

    static inline bool ensure_wsa() {
        static std::once_flag once; static bool ok = false; std::call_once(once, [&] {
            WSADATA w{}; ok = (WSAStartup(MAKEWORD(2, 2), &w) == 0);
            });
        return ok;
    }

    static void udp_disable_connreset(SOCKET s) {
        DWORD bytes = 0; BOOL newBehavior = FALSE; // FALSE = ignore ICMP 'port unreachable'
        WSAIoctl(s, SIO_UDP_CONNRESET, &newBehavior, sizeof(newBehavior), nullptr, 0, &bytes, nullptr, nullptr);
    }

    // ───────────────────────── ctor / dtor ───────────────────────
    WinSocketIO::WinSocketIO() {
        if (!ensure_wsa()) {
            // Catastrophic; throwing is appropriate (prevents partial bring-up)
            throw std::runtime_error("WSAStartup failed; sockets unavailable");
        }
    }

    WinSocketIO::~WinSocketIO() {
        Stop();
    }

    // ─────────────────────────── Init ────────────────────────────
    // Robust bring-up:
    //  - Validates event handler
    //  - Tries numeric host (if provided) else 0.0.0.0, then 127.0.0.1
    //  - If chosen port busy, auto-bumps up to +7, then tries 0 (ephemeral)
    //  - Sets SO_EXCLUSIVEADDRUSE, turns off UDP connreset, associates with IOCP
    //  - Pre-allocates a fixed Recv context pool
    bool WinSocketIO::Init(const std::string& listenIp, uint16_t listenPort, INetworkIOEvents* eventHandler) {
        if (m_socket != INVALID_SOCKET) {
            RF_NETWORK_INFO("WinSocketIO already initialized (socket={})", (uintptr_t)m_socket);
            return true;
        }

        m_eventHandler = eventHandler;
        if (!m_eventHandler) {
            RF_NETWORK_CRITICAL("WinSocketIO cannot be initialized with a null event handler.");
            return false;
        }

        if (!ensure_wsa()) {
            RF_NETWORK_CRITICAL("WSAStartup failed; sockets unavailable.");
            return false;
        }

        const char* addr_candidates[] = {
            listenIp.empty() ? nullptr : listenIp.c_str(),
            "0.0.0.0",
            "127.0.0.1",
            "155.138.129.238"
        };

        RF_NETWORK_INFO("WinSocketIO bring-up: ip='{}' port={}", listenIp, listenPort);

        SOCKET sock = INVALID_SOCKET; DWORD lastErr = 0; int lastFam = AF_UNSPEC; bool bound = false;

        for (const char* ip : addr_candidates) {
            if (!ip) continue; // skip null entry

            // try requested, +1..+7, then 0 (ephemeral)
            for (int attempt = 0; attempt < 9; ++attempt) {
                uint16_t port_try = (attempt < 8) ? static_cast<uint16_t>(listenPort + attempt) : 0;

                addrinfo hints{}; hints.ai_family = AF_UNSPEC; hints.ai_socktype = SOCK_DGRAM; hints.ai_protocol = IPPROTO_UDP; hints.ai_flags = AI_NUMERICHOST;
                addrinfo* res = nullptr; char portStr[16]{}; _snprintf_s(portStr, _countof(portStr), _TRUNCATE, "%u", (unsigned)port_try);
                const int gai = getaddrinfo(ip, portStr, &hints, &res);
                if (gai != 0) { RF_NETWORK_ERROR("getaddrinfo('{}',{}) failed: {}", ip, port_try, gai); continue; }

                for (addrinfo* ai = res; ai; ai = ai->ai_next) {
                    lastFam = ai->ai_family;
                    sock = WSASocket(ai->ai_family, ai->ai_socktype, ai->ai_protocol, nullptr, 0, WSA_FLAG_OVERLAPPED);
                    if (sock == INVALID_SOCKET) { lastErr = WSAGetLastError(); RF_NETWORK_WARN("WSASocket family={} failed: {} ({})", ai->ai_family, wsa_err_str(lastErr), lastErr); continue; }

                    // Exclusive bind is more predictable on Windows
                    BOOL exclusive = TRUE; setsockopt(sock, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (const char*)&exclusive, sizeof(exclusive));
                    if (ai->ai_family == AF_INET6) { BOOL v6only = FALSE; setsockopt(sock, IPPROTO_IPV6, IPV6_V6ONLY, (const char*)&v6only, sizeof(v6only)); }
                    udp_disable_connreset(sock);

                    if (bind(sock, ai->ai_addr, (int)ai->ai_addrlen) == SOCKET_ERROR) {
                        lastErr = WSAGetLastError();
                        RF_NETWORK_ERROR("bind({}:{}) family={} failed: {} ({})", ip, port_try, ai->ai_family, wsa_err_str(lastErr), lastErr);
                        closesocket(sock); sock = INVALID_SOCKET; continue;
                    }

                    // success
                    bound = true; break;
                }
                freeaddrinfo(res);
                if (bound) break; // next outer ip
            }
            if (bound) break;
        }

        if (!bound) {
            RF_NETWORK_CRITICAL("WinSocketIO: FAILED to bind after retries. last_family={} last_error={} ({})", lastFam, lastErr, wsa_err_str(lastErr));
            return false;
        }

        // IOCP manager
        m_iocpManager = std::make_unique<IOCPManager>();
        if (!m_iocpManager->Start([this](OverlappedIOContext* ctx, DWORD bytes) { this->OnIOCompleted(ctx, bytes); })) {
            RF_NETWORK_CRITICAL("IOCP Manager start failed.");
            closesocket(sock);
            return false;
        }

        if (!m_iocpManager->AssociateSocket(sock)) {
            RF_NETWORK_CRITICAL("Failed to associate socket with IOCP ({}).", (uintptr_t)sock);
            m_iocpManager->Stop(); m_iocpManager.reset(); closesocket(sock);
            return false;
        }

        m_socket = sock; // install live socket only after IOCP is ready

        // Pre-allocate receive contexts
        constexpr int POOL_SIZE = 128;
        m_receiveContextPool.reserve(POOL_SIZE);
        m_freeReceiveContexts.reserve(POOL_SIZE);
        for (int i = 0; i < POOL_SIZE; ++i) {
            auto ctx = std::make_unique<OverlappedIOContext>(IOOperationType::Recv);
            m_freeReceiveContexts.push_back(ctx.get());
            m_receiveContextPool.push_back(std::move(ctx));
        }
        RF_NETWORK_DEBUG("Receive context pool initialized with {} contexts.", POOL_SIZE);

        return true;
    }

    // ─────────────────────────── Start/Stop ──────────────────────
    bool WinSocketIO::Start() {
        if (m_isRunning) return true;
        if (m_socket == INVALID_SOCKET || !m_iocpManager) {
            RF_NETWORK_CRITICAL("WinSocketIO::Start called before Init.");
            return false;
        }

        m_isRunning = true;
        RF_NETWORK_INFO("WinSocketIO started. Posting initial receive requests.");

        int postedCount = 0;
        {
            std::lock_guard<std::mutex> lock(m_poolMutex);
            for (auto* context : m_freeReceiveContexts) {
                if (PostReceive(context)) ++postedCount;
            }
            m_freeReceiveContexts.clear();
        }

        if (postedCount <= 0) {
            RF_NETWORK_ERROR("No initial receives could be posted. Check socket state / IOCP.");
            m_isRunning = false;
            return false;
        }

        RF_NETWORK_DEBUG("Posted {} initial receive requests.", postedCount);
        return true;
    }

    void WinSocketIO::Stop() {
        const bool wasRunning = m_isRunning.exchange(false);
        RF_NETWORK_INFO("WinSocketIO stopping... (wasRunning={})", wasRunning ? "true" : "false");

        if (m_socket != INVALID_SOCKET) {
            closesocket(m_socket);
            m_socket = INVALID_SOCKET;
        }

        if (m_iocpManager) {
            m_iocpManager->Stop(); // joins worker threads
        }
    }

    // ─────────────────────────── SendData ────────────────────────
    bool WinSocketIO::SendData(const NetworkEndpoint& recipient, const uint8_t* data, uint32_t size) {
        if (!m_isRunning || data == nullptr || size == 0) {
            RF_NETWORK_WARN("SendData guard failed: running={} data={} size={}", m_isRunning ? 1 : 0, (void*)data != nullptr, size);
            return false;
        }
        if (m_socket == INVALID_SOCKET) {
            RF_NETWORK_ERROR("SendData called with invalid socket.");
            return false;
        }

        auto sendContext = new OverlappedIOContext(IOOperationType::Send, size);
        std::memcpy(sendContext->buffer.data(), data, size);
        sendContext->wsaBuf.len = size;
        sendContext->endpoint = recipient;
        sendContext->remoteAddrNative = recipient.ToSockAddr();

        DWORD bytesSent = 0;
        int result = WSASendTo(
            m_socket, &sendContext->wsaBuf, 1, &bytesSent, 0,
            (SOCKADDR*)&sendContext->remoteAddrNative, sizeof(sendContext->remoteAddrNative),
            &sendContext->overlapped, NULL
        );

        if (result == SOCKET_ERROR) {
            int error = WSAGetLastError();
            if (error != WSA_IO_PENDING) {
                RF_NETWORK_ERROR("WSASendTo to {} failed: {} ({})", recipient.ToString(), error, wsa_err_str(error));
                delete sendContext;
                return false;
            }
        }

        RF_NETWORK_TRACE("Posted send of {} bytes to {}.", size, recipient.ToString());
        return true;
    }

    // ──────────────────────── Recv path (IOCP) ───────────────────
    void WinSocketIO::OnIOCompleted(OverlappedIOContext* context, DWORD bytesTransferred) {
        if (!context) return;

        if (!m_isRunning) {
            if (context->operationType == IOOperationType::Send) delete context; // fire-and-forget
            return;
        }

        switch (context->operationType) {
        case IOOperationType::Recv: {
            if (bytesTransferred > 0) {
                context->endpoint = NetworkEndpoint(context->remoteAddrNative);
                RF_NETWORK_TRACE("Received {} bytes from {}.", bytesTransferred, context->endpoint.ToString());
                m_eventHandler->OnRawDataReceived(
                    context->endpoint, (const uint8_t*)context->buffer.data(), bytesTransferred, context
                );
                // Handler must call ReturnReceiveContext(context) when done (or we re-post below).
            }
            // Always re-post the receive to keep the pump alive.
            PostReceive(context);
            break;
        }
        case IOOperationType::Send: {
            RF_NETWORK_TRACE("Send to {} completed, bytes={}.", context->endpoint.ToString(), bytesTransferred);
            m_eventHandler->OnSendCompleted(context, bytesTransferred > 0, bytesTransferred);
            delete context; // Send contexts are per-op allocations
            break;
        }
        default:
            RF_NETWORK_WARN("Unhandled IOOperationType in OnIOCompleted.");
            break;
        }
    }

    bool WinSocketIO::PostReceive(OverlappedIOContext* context) {
        if (!context) return false;
        if (!m_isRunning) { ReturnReceiveContext(context); return false; }
        if (m_socket == INVALID_SOCKET) { ReturnReceiveContext(context); return false; }

        context->ResetForReceive();
        DWORD flags = 0; DWORD bytesReceived = 0;

        int result = WSARecvFrom(
            m_socket, &context->wsaBuf, 1, &bytesReceived, &flags,
            (SOCKADDR*)&context->remoteAddrNative, &context->remoteAddrNativeLen,
            &context->overlapped, NULL
        );

        if (result == SOCKET_ERROR) {
            int error = WSAGetLastError();
            if (error != WSA_IO_PENDING) {
                if (m_isRunning) RF_NETWORK_ERROR("WSARecvFrom failed: {} ({})", error, wsa_err_str(error));
                ReturnReceiveContext(context);
                return false;
            }
        }
        return true;
    }

    // ─────────────────────── receive context pool ─────────────────
    OverlappedIOContext* WinSocketIO::GetFreeReceiveContext() {
        std::lock_guard<std::mutex> lock(m_poolMutex);
        if (m_freeReceiveContexts.empty()) {
            RF_NETWORK_WARN("Receive context pool exhausted. Allocating a new context.");
            auto up = std::make_unique<OverlappedIOContext>(IOOperationType::Recv);
            auto* ptr = up.get();
            m_receiveContextPool.push_back(std::move(up));
            return ptr;
        }
        OverlappedIOContext* ctx = m_freeReceiveContexts.back();
        m_freeReceiveContexts.pop_back();
        return ctx;
    }

    void WinSocketIO::ReturnReceiveContext(OverlappedIOContext* context) {
        std::lock_guard<std::mutex> lock(m_poolMutex);
        m_freeReceiveContexts.push_back(context);
    }

    bool WinSocketIO::IsRunning() const { return m_isRunning; }

} // namespace RiftNet::Networking
