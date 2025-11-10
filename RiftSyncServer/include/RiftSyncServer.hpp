#pragma once
#include <cstdint>

namespace riftcmd { struct Command; } // fwd decl from your command parser

class RiftSyncServer {
public:
    RiftSyncServer();
    ~RiftSyncServer();

    bool init(uint32_t dt_us, uint64_t start_tick);
    bool start_network(uint16_t port);
    void tick_once();
    void shutdown();

    void enqueue_command(const riftcmd::Command&);

    // Optional helpers used by your console / tests:
    void spawn_entities_clustered(uint32_t n,
        float ringRadiusM = 150.f,
        int   clusters = 6,
        float clusterRadius = 8.f,
        bool  make_ai = true);

    bool ConsoleAscDump();
    bool ConsoleAscRank(uint32_t nodeId);

private:
    struct Impl;   // opaque implementation (defined in .cpp)
    Impl* impl_;   // owned
};
