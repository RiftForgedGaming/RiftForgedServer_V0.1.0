// riftnet_abi.cpp — standalone C-ABI over WinSock (no other Rift headers)

//#if defined(_WIN32) && !defined(RIFTNET_API_EXPORTS)
//#  define RIFTNET_API_EXPORTS 1
//#endif
//
//// Lean Windows + WinSock
//#define WIN32_LEAN_AND_MEAN
//#include <windows.h>
//#include <winsock2.h>
//#include <ws2tcpip.h>
//#pragma comment(lib, "Ws2_32.lib")
//
//// C runtime / STL
//#include <atomic>
//#include <cstdint>
//#include <cstring>
//#include <mutex>
//#include <thread>
//#include <unordered_map>
//#include <vector>
//
//// Only include the C-ABI header (do NOT include your C++ headers here)
//#include "../../include/RiftNet/riftnet_c.h"
//
//// ---------- WSA bootstrap ----------
//static void wsa_init_once() {
//    static std::once_flag flag;
//    std::call_once(flag, []() {
//        WSADATA wsa{};
//        WSAStartup(MAKEWORD(2, 2), &wsa);
//        });
//}
//
//// ---------- small helpers ----------
//static inline void maybe_invoke(RiftEventCallback cb, void* user, const RiftEvent& ev) noexcept {
//    if (cb) cb(&ev, user);
//}
//
//static bool send_all(SOCKET s, const uint8_t* data, size_t size) {
//    const char* p = reinterpret_cast<const char*>(data);
//    size_t left = size;
//    while (left > 0) {
//        int to_send = static_cast<int>(left > INT32_MAX ? INT32_MAX : left);
//        int n = ::send(s, p, to_send, 0);
//        if (n <= 0) return false;
//        p += n;
//        left -= n;
//    }
//    return true;
//}
//
//// ---------- Opaque handles (we define the bodies here) ----------
//struct RiftClient {
//    SOCKET              sock = INVALID_SOCKET;
//    std::thread         rx_thread;
//    std::atomic<bool>   running{ false };
//    std::mutex          send_mtx;
//    RiftEventCallback   cb = nullptr;
//    void* user = nullptr;
//};
//
//struct ServerConn; // fwd
//
//struct RiftServer {
//    SOCKET                                listen_sock = INVALID_SOCKET;
//    std::thread                           accept_thread;
//    std::atomic<bool>                     running{ false };
//    std::mutex                            clients_mtx;
//    std::unordered_map<RiftClientId, ServerConn*> clients;
//    std::atomic<uint64_t>                 next_id{ 1 };
//    RiftEventCallback                     cb = nullptr;
//    void* user = nullptr;
//};
//
//struct ServerConn {
//    SOCKET            sock = INVALID_SOCKET;
//    std::thread       rx_thread;
//    std::atomic<bool> alive{ true };
//    RiftClientId      id = 0;
//    RiftServer* parent = nullptr;
//
//    ServerConn(RiftServer* srv, SOCKET s, RiftClientId cid)
//        : sock(s), id(cid), parent(srv) {
//    }
//};
//
//// ---------- client rx loop ----------
//static void client_rx_loop(RiftClient* c) {
//    std::vector<uint8_t> buf(8192);
//    while (c->running.load(std::memory_order_relaxed)) {
//        int n = ::recv(c->sock, reinterpret_cast<char*>(buf.data()), static_cast<int>(buf.size()), 0);
//        if (n > 0) {
//            RiftEvent ev{};
//            ev.type = RIFT_EVENT_PACKET_RECEIVED;
//            ev.data.packet.sender_id = 0; // client side => 0 per header comment
//            ev.data.packet.data = buf.data();
//            ev.data.packet.size = static_cast<size_t>(n);
//            maybe_invoke(c->cb, c->user, ev);
//        }
//        else if (n == 0) {
//            // graceful close
//            break;
//        }
//        else {
//            int err = WSAGetLastError();
//            if (err == WSAEWOULDBLOCK || err == WSAEINTR) continue;
//            break;
//        }
//    }
//    // closed
//    if (c->cb) {
//        RiftEvent ev{};
//        ev.type = RIFT_EVENT_CLIENT_DISCONNECTED;
//        ev.data.client_id = 0;
//        maybe_invoke(c->cb, c->user, ev);
//    }
//}
//
//// ---------- server per-connection rx loop ----------
//static void server_conn_rx_loop(ServerConn* sc) {
//    std::vector<uint8_t> buf(8192);
//    while (sc->alive.load(std::memory_order_relaxed)) {
//        int n = ::recv(sc->sock, reinterpret_cast<char*>(buf.data()), static_cast<int>(buf.size()), 0);
//        if (n > 0) {
//            RiftEvent ev{};
//            ev.type = RIFT_EVENT_PACKET_RECEIVED;
//            ev.data.packet.sender_id = sc->id;
//            ev.data.packet.data = buf.data();
//            ev.data.packet.size = static_cast<size_t>(n);
//            maybe_invoke(sc->parent->cb, sc->parent->user, ev);
//        }
//        else if (n == 0) {
//            // peer closed
//            break;
//        }
//        else {
//            int err = WSAGetLastError();
//            if (err == WSAEWOULDBLOCK || err == WSAEINTR) continue;
//            break;
//        }
//    }
//
//    // notify disconnect
//    RiftEvent ev{};
//    ev.type = RIFT_EVENT_CLIENT_DISCONNECTED;
//    ev.data.client_id = sc->id;
//    maybe_invoke(sc->parent->cb, sc->parent->user, ev);
//
//    // remove from server map
//    {
//        std::lock_guard<std::mutex> lk(sc->parent->clients_mtx);
//        auto it = sc->parent->clients.find(sc->id);
//        if (it != sc->parent->clients.end()) sc->parent->clients.erase(it);
//    }
//
//    sc->alive.store(false, std::memory_order_relaxed);
//    if (sc->sock != INVALID_SOCKET) { ::closesocket(sc->sock); sc->sock = INVALID_SOCKET; }
//    delete sc; // owned by map; erase happened above, safe to free here
//}
//
//// ---------- server accept loop ----------
//static void server_accept_loop(RiftServer* s) {
//    // signal started
//    if (s->cb) {
//        RiftEvent ev{};
//        ev.type = RIFT_EVENT_SERVER_START;
//        maybe_invoke(s->cb, s->user, ev);
//    }
//
//    while (s->running.load(std::memory_order_relaxed)) {
//        sockaddr_storage ss{};
//        int slen = sizeof(ss);
//        SOCKET cl = ::accept(s->listen_sock, reinterpret_cast<sockaddr*>(&ss), &slen);
//        if (cl == INVALID_SOCKET) {
//            int err = WSAGetLastError();
//            if (!s->running.load() && (err == WSAEINVAL || err == WSAENOTSOCK)) break; // socket closed while stopping
//            // brief sleep to avoid spin
//            std::this_thread::sleep_for(std::chrono::milliseconds(2));
//            continue;
//        }
//
//        // assign id
//        RiftClientId cid = s->next_id.fetch_add(1, std::memory_order_relaxed);
//
//        // non-blocking optional (not required)
//        u_long nb = 1; ioctlsocket(cl, FIONBIO, &nb);
//
//        // install into map
//        auto* conn = new ServerConn(s, cl, cid);
//        {
//            std::lock_guard<std::mutex> lk(s->clients_mtx);
//            s->clients.emplace(cid, conn);
//        }
//
//        // notify connected
//        if (s->cb) {
//            RiftEvent ev{};
//            ev.type = RIFT_EVENT_CLIENT_CONNECTED;
//            ev.data.client_id = cid;
//            maybe_invoke(s->cb, s->user, ev);
//        }
//
//        // spawn rx thread
//        conn->rx_thread = std::thread(server_conn_rx_loop, conn);
//        conn->rx_thread.detach(); // it deletes itself when done
//    }
//
//    // signal stopped
//    if (s->cb) {
//        RiftEvent ev{};
//        ev.type = RIFT_EVENT_SERVER_STOP;
//        maybe_invoke(s->cb, s->user, ev);
//    }
//}
//
//// =====================================================================
////                              C-ABI
//// =====================================================================
//
//extern "C" RIFTNET_API
//uint32_t RIFTNET_CALL rift_get_abi_version(void) {
//    return RIFTNET_ABI_VERSION;
//}
//
//// ---------- Client API ----------
//
//extern "C" RIFTNET_API
//RiftClientHandle RIFTNET_CALL rift_client_create(const RiftClientConfig* cfg) {
//    wsa_init_once();
//    auto* c = new RiftClient();
//    if (cfg) { c->cb = cfg->event_callback; c->user = cfg->user_data; }
//    return c;
//}
//
//extern "C" RIFTNET_API
//void RIFTNET_CALL rift_client_destroy(RiftClientHandle client) {
//    if (!client) return;
//    if (client->running.load()) {
//        client->running.store(false);
//        ::shutdown(client->sock, SD_BOTH);
//        if (client->rx_thread.joinable()) client->rx_thread.join();
//    }
//    if (client->sock != INVALID_SOCKET) ::closesocket(client->sock);
//    delete client;
//}
//
//extern "C" RIFTNET_API
//RiftResult RIFTNET_CALL rift_client_connect(RiftClientHandle client, const char* host_address, uint16_t port) {
//    if (!client || !host_address) return RIFT_ERROR_INVALID_PARAMETER;
//    wsa_init_once();
//
//    // resolve
//    addrinfo hints{}; hints.ai_socktype = SOCK_STREAM; hints.ai_family = AF_UNSPEC; hints.ai_protocol = IPPROTO_TCP;
//    char port_str[16]{};
//    _snprintf_s(port_str, sizeof(port_str), _TRUNCATE, "%u", static_cast<unsigned>(port));
//    addrinfo* res = nullptr;
//    if (::getaddrinfo(host_address, port_str, &hints, &res) != 0) {
//        return RIFT_ERROR_CONNECTION_FAILED;
//    }
//
//    SOCKET s = INVALID_SOCKET;
//    for (addrinfo* p = res; p; p = p->ai_next) {
//        s = ::socket(p->ai_family, p->ai_socktype, p->ai_protocol);
//        if (s == INVALID_SOCKET) continue;
//        if (::connect(s, p->ai_addr, (int)p->ai_addrlen) == 0) break;
//        ::closesocket(s); s = INVALID_SOCKET;
//    }
//    ::freeaddrinfo(res);
//
//    if (s == INVALID_SOCKET) return RIFT_ERROR_CONNECTION_FAILED;
//
//    // set nonblocking optional
//    u_long nb = 1; ioctlsocket(s, FIONBIO, &nb);
//
//    client->sock = s;
//    client->running.store(true);
//    client->rx_thread = std::thread(client_rx_loop, client);
//    return RIFT_SUCCESS;
//}
//
//extern "C" RIFTNET_API
//void RIFTNET_CALL rift_client_disconnect(RiftClientHandle client) {
//    if (!client) return;
//    if (!client->running.exchange(false)) return;
//    ::shutdown(client->sock, SD_BOTH);
//    if (client->rx_thread.joinable()) client->rx_thread.join();
//    if (client->sock != INVALID_SOCKET) { ::closesocket(client->sock); client->sock = INVALID_SOCKET; }
//}
//
//extern "C" RIFTNET_API
//RiftResult RIFTNET_CALL rift_client_send(RiftClientHandle client, const uint8_t* data, size_t size) {
//    if (!client || !data || size == 0) return RIFT_ERROR_INVALID_PARAMETER;
//    if (client->sock == INVALID_SOCKET)  return RIFT_ERROR_INVALID_HANDLE;
//    std::lock_guard<std::mutex> lk(client->send_mtx);
//    return send_all(client->sock, data, size) ? RIFT_SUCCESS : RIFT_ERROR_SEND_FAILED;
//}
//
//extern "C" RIFTNET_API
//RiftResult RIFTNET_CALL rift_client_poll(RiftClientHandle /*client*/, uint32_t max_millis) {
//    // Our client runs an RX thread; poll is a cooperative sleep to allow user pumps.
//    if (max_millis) std::this_thread::sleep_for(std::chrono::milliseconds(max_millis));
//    return RIFT_SUCCESS;
//}
//
//// ---------- Server API ----------
//
//extern "C" RIFTNET_API
//RiftServerHandle RIFTNET_CALL rift_server_create(const RiftServerConfig* cfg) {
//    if (!cfg || !cfg->host_address) return nullptr;
//    wsa_init_once();
//
//    auto* s = new RiftServer();
//    s->cb = cfg->event_callback;
//    s->user = cfg->user_data;
//
//    // resolve bind address
//    addrinfo hints{}; hints.ai_socktype = SOCK_STREAM; hints.ai_family = AF_UNSPEC; hints.ai_protocol = IPPROTO_TCP; hints.ai_flags = AI_PASSIVE;
//    char port_str[16]{};
//    _snprintf_s(port_str, sizeof(port_str), _TRUNCATE, "%u", static_cast<unsigned>(cfg->port));
//    addrinfo* res = nullptr;
//    if (::getaddrinfo(cfg->host_address, port_str, &hints, &res) != 0) {
//        delete s; return nullptr;
//    }
//
//    SOCKET ls = INVALID_SOCKET;
//    for (addrinfo* p = res; p; p = p->ai_next) {
//        ls = ::socket(p->ai_family, p->ai_socktype, p->ai_protocol);
//        if (ls == INVALID_SOCKET) continue;
//
//        // allow quick reuse
//        int yes = 1; setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&yes), sizeof(yes));
//
//        if (::bind(ls, p->ai_addr, (int)p->ai_addrlen) == 0) {
//            if (::listen(ls, SOMAXCONN) == 0) break;
//        }
//        ::closesocket(ls); ls = INVALID_SOCKET;
//    }
//    ::freeaddrinfo(res);
//
//    if (ls == INVALID_SOCKET) { delete s; return nullptr; }
//
//    // non-blocking optional
//    u_long nb = 1; ioctlsocket(ls, FIONBIO, &nb);
//
//    s->listen_sock = ls;
//    return s;
//}
//
//extern "C" RIFTNET_API
//void RIFTNET_CALL rift_server_destroy(RiftServerHandle server) {
//    if (!server) return;
//    rift_server_stop(server);
//    if (server->listen_sock != INVALID_SOCKET) {
//        ::closesocket(server->listen_sock);
//        server->listen_sock = INVALID_SOCKET;
//    }
//    // Close any stragglers (should be none)
//    {
//        std::lock_guard<std::mutex> lk(server->clients_mtx);
//        for (auto& kv : server->clients) {
//            ServerConn* c = kv.second;
//            if (!c) continue;
//            c->alive.store(false);
//            ::shutdown(c->sock, SD_BOTH);
//            // threads were detached; sockets closed in thread
//        }
//        server->clients.clear();
//    }
//    delete server;
//}
//
//extern "C" RIFTNET_API
//RiftResult RIFTNET_CALL rift_server_start(RiftServerHandle server) {
//    if (!server) return RIFT_ERROR_INVALID_HANDLE;
//    if (server->running.exchange(true)) return RIFT_SUCCESS; // already running
//    server->accept_thread = std::thread(server_accept_loop, server);
//    return RIFT_SUCCESS;
//}
//
//extern "C" RIFTNET_API
//void RIFTNET_CALL rift_server_stop(RiftServerHandle server) {
//    if (!server) return;
//    if (!server->running.exchange(false)) return;
//    // Closing listen socket will wake accept()
//    if (server->listen_sock != INVALID_SOCKET) ::closesocket(server->listen_sock);
//    if (server->accept_thread.joinable()) server->accept_thread.join();
//
//    // Stop/close all clients
//    std::lock_guard<std::mutex> lk(server->clients_mtx);
//    for (auto& kv : server->clients) {
//        ServerConn* c = kv.second;
//        if (!c) continue;
//        c->alive.store(false);
//        ::shutdown(c->sock, SD_BOTH);
//        // threads are detached; they will cleanup & erase themselves
//    }
//    server->clients.clear();
//}
//
//extern "C" RIFTNET_API
//RiftResult RIFTNET_CALL rift_server_send(RiftServerHandle server, RiftClientId client_id,
//    const uint8_t* data, size_t size) {
//    if (!server || !data || size == 0) return RIFT_ERROR_INVALID_PARAMETER;
//    std::lock_guard<std::mutex> lk(server->clients_mtx);
//    auto it = server->clients.find(client_id);
//    if (it == server->clients.end() || !it->second) return RIFT_ERROR_INVALID_HANDLE;
//    SOCKET s = it->second->sock;
//    return send_all(s, data, size) ? RIFT_SUCCESS : RIFT_ERROR_SEND_FAILED;
//}
//
//extern "C" RIFTNET_API
//RiftResult RIFTNET_CALL rift_server_broadcast(RiftServerHandle server, const uint8_t* data, size_t size) {
//    if (!server || !data || size == 0) return RIFT_ERROR_INVALID_PARAMETER;
//    std::lock_guard<std::mutex> lk(server->clients_mtx);
//    bool ok = true;
//    for (auto& kv : server->clients) {
//        ServerConn* c = kv.second;
//        if (!c) continue;
//        if (!send_all(c->sock, data, size)) ok = false;
//    }
//    return ok ? RIFT_SUCCESS : RIFT_ERROR_SEND_FAILED;
//}
