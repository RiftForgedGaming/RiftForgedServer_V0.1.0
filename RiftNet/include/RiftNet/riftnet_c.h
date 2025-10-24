#ifndef RIFTNET_C_H
#define RIFTNET_C_H

#include <stdint.h>
#include <stddef.h>

/* Export / import */
#if defined(RIFTNET_STATIC)
#define RIFTNET_API
#elif defined(_WIN32)
#ifdef RIFTNET_API_EXPORTS
#define RIFTNET_API __declspec(dllexport)
#else
#define RIFTNET_API __declspec(dllimport)
#endif
#else
#define RIFTNET_API
#endif

/* Calling convention (cdecl by default) */
#ifndef RIFTNET_CALL
#define RIFTNET_CALL
#endif

#ifdef __cplusplus
extern "C" {
#endif

    /* ---------- ABI version guard ---------- */
#define RIFTNET_ABI_VERSION 0x00010000u  /* major<<16 | minor */
    RIFTNET_API uint32_t RIFTNET_CALL rift_get_abi_version(void);

    /* ---------- Opaque handles ---------- */
    typedef struct RiftServer* RiftServerHandle;
    typedef struct RiftClient* RiftClientHandle;

    /* ---------- Basic types ---------- */
    typedef uint64_t RiftClientId;

    typedef enum RiftResult {
        RIFT_SUCCESS = 0,
        RIFT_ERROR_GENERIC = -1,
        RIFT_ERROR_INVALID_HANDLE = -2,
        RIFT_ERROR_INVALID_PARAMETER = -3,
        RIFT_ERROR_SOCKET_CREATION_FAILED = -4,
        RIFT_ERROR_SOCKET_BIND_FAILED = -5,
        RIFT_ERROR_CONNECTION_FAILED = -6,
        RIFT_ERROR_SEND_FAILED = -7,
        RIFT_ERROR_IOCP_CREATION_FAILED = -8,
    } RiftResult;

    typedef enum RiftEventType {
        RIFT_EVENT_SERVER_START = 0,
        RIFT_EVENT_SERVER_STOP = 1,
        RIFT_EVENT_CLIENT_CONNECTED = 2,
        RIFT_EVENT_CLIENT_DISCONNECTED = 3,
        RIFT_EVENT_PACKET_RECEIVED = 4,
    } RiftEventType;

    typedef struct RiftPacket {
        const uint8_t* data;
        size_t         size;
        RiftClientId   sender_id; /* 0 on client */
    } RiftPacket;

    typedef struct RiftEvent {
        RiftEventType type;
        union {
            RiftPacket   packet;
            RiftClientId client_id;
        } data;
    } RiftEvent;

    typedef void (*RiftEventCallback)(const RiftEvent* event, void* user_data);

    typedef struct RiftServerConfig {
        const char* host_address;
        uint16_t           port;
        RiftEventCallback  event_callback;
        void* user_data;
    } RiftServerConfig;

    typedef struct RiftClientConfig {
        RiftEventCallback  event_callback;
        void* user_data;
    } RiftClientConfig;

    /* ---------- Client API ---------- */
    RIFTNET_API RiftClientHandle RIFTNET_CALL rift_client_create(const RiftClientConfig* config);
    RIFTNET_API void             RIFTNET_CALL rift_client_destroy(RiftClientHandle client);
    RIFTNET_API RiftResult       RIFTNET_CALL rift_client_connect(RiftClientHandle client, const char* host_address, uint16_t port);
    RIFTNET_API void             RIFTNET_CALL rift_client_disconnect(RiftClientHandle client);
    RIFTNET_API RiftResult       RIFTNET_CALL rift_client_send(RiftClientHandle client, const uint8_t* data, size_t size);
    RIFTNET_API RiftResult       RIFTNET_CALL rift_client_poll(RiftClientHandle client, uint32_t max_millis);

    /* ---------- Server API ---------- */
    RIFTNET_API RiftServerHandle RIFTNET_CALL rift_server_create(const RiftServerConfig* config);
    RIFTNET_API void             RIFTNET_CALL rift_server_destroy(RiftServerHandle server);
    RIFTNET_API RiftResult       RIFTNET_CALL rift_server_start(RiftServerHandle server);
    RIFTNET_API void             RIFTNET_CALL rift_server_stop(RiftServerHandle server);
    RIFTNET_API RiftResult       RIFTNET_CALL rift_server_send(RiftServerHandle server, RiftClientId client_id, const uint8_t* data, size_t size);
    RIFTNET_API RiftResult       RIFTNET_CALL rift_server_broadcast(RiftServerHandle server, const uint8_t* data, size_t size);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* RIFTNET_C_H */
