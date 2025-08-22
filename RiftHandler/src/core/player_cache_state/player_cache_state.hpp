#pragma once
#include <cstdint>
#include "../common_types/common_types.hpp"

namespace RiftHandler::Cache {

    using Shared::Vec3;
    using Shared::Quaternion;
    using Shared::StatusEffectCategory;

#pragma pack(push, 1)

    struct PlayerStateCache {
        // Primary player identifier
        uint64_t player_id;

        // Core physics state
        Vec3     position;
        Quaternion orientation;
        Vec3     velocity;

        // Combat state
        int32_t  current_health;
        int32_t  max_health;

        // Status effect bitfield OR fixed array depending on desired design
        StatusEffectCategory active_status_effects[16]; // Adjust size based on max supported

        // TTL is managed externally (in Redis/Dragonfly), not stored here
        uint16_t current_zone_id;
    };

#pragma pack(pop)

} // namespace RiftHandler::Cache
