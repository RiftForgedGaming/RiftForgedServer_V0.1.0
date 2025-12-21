// File: RiftTypes/include/RiftShared/EntityMeta

#pragma once
#include <cstdint>
#include "Ids.hpp"
#include "NetIds.hpp"

namespace RF {

    using ArchetypeID = uint32_t;

    enum EntityFlags : uint32_t {
        EntFlag_Player = 1u << 0,
        EntFlag_NPC = 1u << 1,
        EntFlag_Monster = 1u << 2,
        EntFlag_Boss = 1u << 3,
        EntFlag_Interactable = 1u << 10,
        EntFlag_VAELITH = 1u << 11,
        EntFlag_Projectile = 1u << 12,
    };

    struct EntityMeta {
        EntityID    id{};
        NetEntityID netId{ 0 };
        ArchetypeID archetype{ 0 };
        ClientID    owner{ 0 };     // 0 = server-owned
        uint32_t    flags{ 0 };
        uint16_t    team{ 0 };
    };

} // namespace RF
