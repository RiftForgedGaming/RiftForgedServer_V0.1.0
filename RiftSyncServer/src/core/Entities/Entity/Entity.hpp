// Entity.hpp
#pragma once
#include "../EntityID/EntityID.hpp"
#include <cstdint>

namespace RF {
    using ClientID = uint32_t;        // your connection id type
    using ArchetypeID = uint32_t;     // hash or enum of NPC/enemy type

    struct Transform {
        float px{}, py{}, pz{};
        float yaw{};
    };

    struct Entity {
        EntityID    id{};
        ArchetypeID archetype{ 0 };
        ClientID    owner{ 0 };         // 0 = server-owned (NPC/world)
        Transform   xform{};
        uint32_t    physHandle{ 0 };    // if you bind to RiftPhys later
        uint32_t    flags{ 0 };
    };

    enum : uint32_t {
        EntFlag_Player = 1u << 0,
        EntFlag_NPC = 1u << 1,
    };
}
