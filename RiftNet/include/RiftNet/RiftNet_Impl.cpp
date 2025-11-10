//#define RIFTNET_API_EXPORTS
//#include "riftnet_c.h"   // your header shown above
//#ifdef _WIN32
//#include <windows.h>
//#endif
//#include <atomic>
//#include <thread>
//
//struct RiftServer { std::atomic<bool> running{ false }; RiftServerConfig cfg{}; };
//struct RiftClient { /* stub */ };
//
//extern "C" {
//
//    // -------- ABI/version --------
//    RIFTNET_API uint32_t RIFTNET_CALL rift_get_abi_version(void) {
//        return RIFTNET_ABI_VERSION;
//    }
//
//    // -------- Client stubs --------
//    RIFTNET_API RiftClientHandle RIFTNET_CALL rift_client_create(const RiftClientConfig*) {
//        return reinterpret_cast<RiftClientHandle>(new RiftClient());
//    }
//    RIFTNET_API void RIFTNET_CALL rift_client_destroy(RiftClientHandle c) {
//        delete reinterpret_cast<RiftClient*>(c);
//    }
//    RIFTNET_API RiftResult RIFTNET_CALL rift_client_connect(RiftClientHandle, const char*, uint16_t) {
//        return RIFT_ERROR_CONNECTION_FAILED; // stub
//    }
//    RIFTNET_API void RIFTNET_CALL rift_client_disconnect(RiftClientHandle) {}
//    RIFTNET_API RiftResult RIFTNET_CALL rift_client_send(RiftClientHandle, const uint8_t*, size_t) {
//        return RIFT_ERROR_SEND_FAILED; // stub
//    }
//    RIFTNET_API RiftResult RIFTNET_CALL rift_client_poll(RiftClientHandle, uint32_t) {
//        return RIFT_SUCCESS; // no events
//    }
//
//    // -------- Server stubs --------
//    RIFTNET_API RiftServerHandle RIFTNET_CALL rift_server_create(const RiftServerConfig* cfg) {
//        if (!cfg) return nullptr;
//        auto* s = new RiftServer();
//        s->cfg = *cfg;
//        return reinterpret_cast<RiftServerHandle>(s);
//    }
//    RIFTNET_API void RIFTNET_CALL rift_server_destroy(RiftServerHandle h) {
//        delete reinterpret_cast<RiftServer*>(h);
//    }
//    RIFTNET_API RiftResult RIFTNET_CALL rift_server_start(RiftServerHandle h) {
//        if (!h) return RIFT_ERROR_INVALID_HANDLE;
//        auto* s = reinterpret_cast<RiftServer*>(h);
//        if (s->running.exchange(true)) return RIFT_SUCCESS;
//        // fire callback that server “started”
//        if (s->cfg.event_callback) {
//            RiftEvent ev{}; ev.type = RIFT_EVENT_SERVER_START;
//            s->cfg.event_callback(&ev, s->cfg.user_data);
//        }
//        return RIFT_SUCCESS;
//    }
//    RIFTNET_API void RIFTNET_CALL rift_server_stop(RiftServerHandle h) {
//        if (!h) return;
//        auto* s = reinterpret_cast<RiftServer*>(h);
//        if (!s->running.exchange(false)) return;
//        if (s->cfg.event_callback) {
//            RiftEvent ev{}; ev.type = RIFT_EVENT_SERVER_STOP;
//            s->cfg.event_callback(&ev, s->cfg.user_data);
//        }
//    }
//    RIFTNET_API RiftResult RIFTNET_CALL rift_server_send(
//        RiftServerHandle, RiftClientId, const uint8_t*, size_t) {
//        return RIFT_ERROR_SEND_FAILED; // stub
//    }
//    RIFTNET_API RiftResult RIFTNET_CALL rift_server_broadcast(
//        RiftServerHandle, const uint8_t*, size_t) {
//        return RIFT_ERROR_SEND_FAILED; // stub
//    }
//
//} // extern "C"
