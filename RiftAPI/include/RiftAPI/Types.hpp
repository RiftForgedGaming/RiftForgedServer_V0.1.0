// File: RiftAPI/include/RiftAPI/Types.hpp
#pragma once
#include <cstdint>
#include <string>
#include "include/RiftShared/Ids.hpp"
#include "include/RiftShared/Math.hpp"

namespace RiftAPI {

    struct Nearby {
        RF::EntityID id;
        float distSq;
    };

    struct SpawnParams {
        uint32_t archetype{ 0 };
        RF::Transform xform{};
        const char* tag{ nullptr }; // Optional tag for indexing
        int32_t team{ 0 };
    };

} // namespace RiftAPI