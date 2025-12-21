#include "../../include/OASS/SyncServer.hpp"

int main() {
    RiftNet::Logging::Logger::Init();
    oa::SyncServer srv;
    oa::ServerConfig cfg;
    cfg.listenPort = 27015;
    cfg.tickHz = 60;
    cfg.snapshotHz = 20;
    cfg.hostAddress = "0.0.0.0";

    if (!srv.init(cfg)) return 1;
    srv.run();
    srv.shutdown();
    return 0;
}
