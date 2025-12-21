#include <iostream>
#include <thread>
#include <chrono>

#include "include/RiftEventBus/RiftEventBus.hpp"

struct PlayerJoined {
    std::string name;
};

struct CombatEvent {
    int damage;
};

int main() {
    using namespace RFB;
    std::cout << "=== SYNC TEST ===\n";

    auto globalSub = RiftEventBus::Subscribe<PlayerJoined>([](const PlayerJoined& e) {
        std::cout << "[Global] Player joined: " << e.name << "\n";
        });

    EventProfiler::CountEmit<PlayerJoined>();
    EventStats::CountEmit<PlayerJoined>("Global");
    RiftEventBus::Emit(PlayerJoined{ "Brinn" });


    std::cout << "\n=== ASYNC TEST ===\n";

    EventProfiler::CountQueued<PlayerJoined>();
    EventStats::CountQueued<PlayerJoined>("Global");

    RiftEventBus::Post(PlayerJoined{ "AsyncUser" });
    std::cout << "[Main] Processing queue...\n";
    RiftEventBus::ProcessQueue();


    std::cout << "\n=== RAII UNSUBSCRIBE TEST ===\n";

    {
        auto tempSub = RiftEventBus::Subscribe<PlayerJoined>([](const PlayerJoined& e) {
            std::cout << "[Temp] You shouldn't see this after scope exit: " << e.name << "\n";
            });

        RiftEventBus::Emit(PlayerJoined{ "StillSubscribed" });
    }

    // Temp sub should be gone
    RiftEventBus::Emit(PlayerJoined{ "Unsubscribed?" });


    std::cout << "\n=== EVENT CHANNEL TEST ===\n";

    auto combatSub = EventChannel::Global().Subscribe<CombatEvent>("Zone_A", [](const CombatEvent& e) {
        std::cout << "[Zone_A] Damage received: " << e.damage << "\n";
        });

    EventStats::CountEmit<CombatEvent>("Zone_A");
    EventStats::CountEmit<CombatEvent>("Zone_B");

    EventChannel::Global().Emit("Zone_A", CombatEvent{ 42 });
    EventChannel::Global().Emit("Zone_B", CombatEvent{ 99 }); // No output expected


    std::cout << "\n=== DELAYED EVENT TEST ===\n";

    EventProfiler::CountQueued<PlayerJoined>();
    EventStats::CountQueued<PlayerJoined>("Global");

    RiftEventBus::PostDelayed(PlayerJoined{ "DelayedBrinn" }, 2000);
    std::cout << "[Main] Waiting for delayed event...\n";

    for (int i = 0; i < 4; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
        std::cout << "Tick " << i << "\n";
        RiftEventBus::ProcessQueue();
    }

    std::cout << "\n=== EVENT PROFILER REPORT ===\n";
    EventProfiler::PrintReport();

    std::cout << "\n=== EVENT STATS REPORT ===\n";
    EventStats::PrintReport();

    std::cout << "\n=== COMPLETE ===\n";
    return 0;
}