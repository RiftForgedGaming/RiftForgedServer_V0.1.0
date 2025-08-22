// ServerCommands.cpp (excerpt)
#include "pch.h"
#include "../RiftWorld/src/world/Eldoria/World/World.hpp"
#include <sstream>
#include <string>
#include <string_view>
#include <iostream>

namespace RF {

    static bool ParseSpawnArgs(std::string_view args,
        ArchetypeID& outA,
        Transform& outT,
        uint32_t& outCount);

    void cmd_spawn_npc(World& world, std::string_view args) {
        ArchetypeID a; Transform t; uint32_t n;
        if (!ParseSpawnArgs(args, a, t, n)) {
            std::cout << ("usage: spawn_npc <archetypeID> <x> <y> <z> <yaw> [count]\n");
            return;
        }
        for (uint32_t i = 0; i < n; ++i) {
            world.spawnNPC(a, t);
        }
    }

    static bool ParseSpawnArgs(std::string_view args,
        ArchetypeID& outA,
        Transform& outT,
        uint32_t& outCount)
    {
        std::string tmp(args);
        std::istringstream ss{ tmp };          // ← key fix
        uint32_t a; float x, y, z, yaw; uint32_t count = 1;
        if (!(ss >> a >> x >> y >> z >> yaw)) return false;
        if (ss >> count) { /* optional */ }
        outA = a; outT = Transform{ x,y,z,yaw }; outCount = count ? count : 1;
        return true;
    }

} // namespace RF