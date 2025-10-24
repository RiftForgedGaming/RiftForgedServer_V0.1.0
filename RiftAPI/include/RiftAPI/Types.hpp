#pragma once
#include <cstdint>

// Pull in canonical RF types (EntityID, Transform, ArchetypeID, MonsterCreateParams, etc.)
#include "include/RiftState/RiftState.hpp"


namespace RiftAPI {

    struct Vec3 { float x{}, y{}, z{}; };

    struct Nearby {
        RF::EntityID id{};   // uses the real engine type
        float        distSq{};
    };

    struct SpawnParams {
        RF::ArchetypeID archetype{};
        RF::Transform   xform{};
        const char* tag{ nullptr };  // optional labeling for ad-hoc groups
    };

} // namespace RiftAPI
