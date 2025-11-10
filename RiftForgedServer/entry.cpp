// apps/RiftForgedServer/main.cpp
#include "include/RiftSyncServer.hpp"
#include "include/RiftCommands/Parser.hpp"                 // for parseTextLine
#include "utilities/TimerResolution/TimerResolution.hpp"   // if you use it
#include "utilities/logger/Logger.hpp"                     // your logger

#include <thread>
#include <stop_token>
#include <iostream>
#include <chrono>

int main(int argc, char** argv) {
    RiftNet::Logging::Logger::Init();
    TimerResolutionScope _hires(1);

    // Config – keep these literal for now; read from flags later
    const uint32_t dt_us = 5555;
    const uint16_t port = 10102;

    RiftSyncServer server;
    if (!server.init(dt_us, /*start_tick*/0)) return 1;
    if (!server.start_network(port))          return 2;

    std::stop_source stop_src;

    // game loop
    std::jthread loop([&](std::stop_token st) {
        const auto tick_dur = std::chrono::microseconds(dt_us);
        while (!st.stop_requested()) {
            auto t0 = std::chrono::steady_clock::now();
            server.tick_once();
            auto t1 = std::chrono::steady_clock::now();
            auto el = t1 - t0; if (el < tick_dur) std::this_thread::sleep_for(tick_dur - el);
        }
        });

    // stdin admin console (same commands you already support)
    std::jthread console([&](std::stop_token st) {
        std::string line;
        while (!st.stop_requested() && std::getline(std::cin, line)) {
            if (line == "quit" || line == "exit") { stop_src.request_stop(); break; }
            riftcmd::Command cmd{};
            if (line.rfind("asc ", 0) == 0) {
                // convenience pass-throughs if you want them in the exe:
                if (line == "asc dump")    (void)server.ConsoleAscDump();
                else if (line.rfind("asc rank ", 0) == 0) {
                    uint32_t node = 0;
                    std::istringstream(line.substr(9)) >> std::hex >> node;
                    (void)server.ConsoleAscRank(node);
                }
                continue;
            }
            if (riftcmd::parseTextLine(line, cmd)) {
                server.enqueue_command(cmd);
            }
            else if (!line.empty()) {
                std::cout << "[cmd] parse failed: " << line << "\n";
            }
        }
        });

    console.join();
    stop_src.request_stop();
    loop.join();

    server.shutdown();
    return 0;
}
