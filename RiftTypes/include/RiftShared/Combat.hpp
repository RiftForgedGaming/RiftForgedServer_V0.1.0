// File: RiftTypes/include/RiftShared/Combat.hpp
#pragma once
#include <cstdint>
#include <string>
#include "Math.hpp"
#include "Ids.hpp"

namespace RF {

    // Bitflags for damage schools
    static constexpr uint32_t Dmg_Physical = 1u << 0;
    static constexpr uint32_t Dmg_Radiant = 1u << 1;
    static constexpr uint32_t Dmg_Shock = 1u << 2;
    static constexpr uint32_t Dmg_Nature = 1u << 3;
    static constexpr uint32_t Dmg_Frost = 1u << 4;
    static constexpr uint32_t Dmg_Void = 1u << 5;

    struct DamageSpec {
        uint32_t    flags{ 0 };
        float       amount{ 0.0f };
        const char* tag{ nullptr };   // ability name or debug tag
    };

    struct AbilityFX {
        RF::Vec3 from;
        RF::Vec3 to;
        std::string tag;            // e.g. ability name or vfx id
    };

    //inline uint32_t eid_u32(EntityID e) { return e.v; }

} // namespace RiftAbilities
