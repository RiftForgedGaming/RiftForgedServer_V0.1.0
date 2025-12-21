// apps/RiftForgedServer/main.cpp
#include "include/RiftSyncServer/RiftSyncServer.hpp"
#include "include/RiftCommands/Parser.hpp"
#include "utilities/TimerResolution/TimerResolution.hpp"
#include "utilities/logger/Logger.hpp"

#include <stop_token>
#include <thread>
#include <iostream>
#include <sstream>
#include <string>

int main(int argc, char** argv)
{
    (void)argc; (void)argv;

    RiftNet::Logging::Logger::Init();
    TimerResolutionScope _hires(1);

    // ---------------- config ----------------
    RF::RiftSyncServer::Config cfg{};
    cfg.listen_port = 10102;

    // Keep the cadence literal for now (match your prior 5555us idea).
    // If your Config stores hz instead of step_us, set hz and let the server derive step_us.
    cfg.phys_hz = 180.0;   // 1e6 / 5555 ~= 180
    cfg.snapshot_hz = 30.0;    // pick something sane for bring-up
    cfg.outer_dt_us = 1000;    // outer loop pacing; can be 500-2000
    cfg.phys_step_us = 5555;    // fixed step in micros
    cfg.phys_max_catchup = 8;
    cfg.broadcast_snapshots = true;   // bring-up only; AOI path exists too

    // ---------------- sim content ----------------
    // These must be real objects from your GameSim layer.
    // If you have a loader, call it here; otherwise keep them default until you wire it.
    RF::GameSim::Content sim_content{};
    RF::GameSim::Config  sim_cfg{};

    // ---------------- world init ----------------
    // This is where you wire Bullet terrain/bridge init.
    auto world_init = [&](RF::World::RiftWorld& world) -> bool
        {
            // TODO: load terrain, create physics world, etc.
            // Return false if anything fails.
            (void)world;
            return true;
        };

    RF::RiftSyncServer server;
    if (!server.init(cfg, sim_content, sim_cfg, world_init))
        return 1;

    // One stop source for the whole process.
    std::stop_source stop_src;
    std::stop_token  token = stop_src.get_token();

    // Run the server loop on a background thread.
    std::jthread server_thread([&](std::stop_token) {
        server.run(token);
        });

    // ---------------- admin console on main thread ----------------
    // Note: getline() is blocking; keeping it on main avoids join/deadlock nonsense.
    std::string line;
    while (!token.stop_requested() && std::getline(std::cin, line))
    {
        if (line == "quit" || line == "exit") {
            stop_src.request_stop();
            break;
        }

        // Optional convenience commands
        if (line.rfind("asc ", 0) == 0) {
            // If these exist in your server, keep them; otherwise delete this block.
            // Example:
            // if (line == "asc dump")    (void)server.ConsoleAscDump();
            // else if (line.rfind("asc rank ", 0) == 0) {
            //     uint32_t node = 0;
            //     std::istringstream iss(line.substr(9));
            //     iss >> std::hex >> node;
            //     (void)server.ConsoleAscRank(node);
            // }
            continue;
        }

        //riftcmd::Command cmd{};
        //if (riftcmd::parseTextLine(line, cmd)) {
        //    server.enqueue_command(cmd);
        //}
        //else if (!line.empty()) {
        //    std::cout << "[cmd] parse failed: " << line << "\n";
        //}
    }

    // EOF on stdin should still terminate the server deterministically.
    stop_src.request_stop();

    // server_thread joins automatically on destruction, but explicit join is fine.
    server_thread.join();

    // Call this only if your RiftSyncServer actually exposes it.
    // server.shutdown();

    return 0;
}
