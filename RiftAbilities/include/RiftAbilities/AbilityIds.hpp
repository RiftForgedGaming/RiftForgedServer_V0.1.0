#pragma once
#include <string_view>
#include <cstdint>

namespace RiftAbilities {

    // FNV-1a 32-bit (constexpr) — share with client so UseAbilityMsg.ability_id matches.
    constexpr uint32_t fnv1a32(std::string_view s) {
        uint32_t h = 0x811C9DC5u;
        for (char c : s) { h ^= uint8_t(c); h *= 0x01000193u; }
        return h;
    }

    // Canonical ability IDs (string paths keep it readable in design docs)
    static constexpr uint32_t A_RIFTSTEP = fnv1a32("player/rift/riftstep");
    static constexpr uint32_t A_PLAYER_SOLAR_L1_SOLAR_BURST = fnv1a32("player/solar/L1_Solar_Burst");
    // Fill out solar later...
    // static constexpr uint32_t A_PLAYER_SOLAR_L3_SUNSCORCH  = fnv1a32("player/solar/L3_Sunscorch");
    // static constexpr uint32_t A_PLAYER_SOLAR_L5_SOLAR_FLARE= fnv1a32("player/solar/L5_Solar_Flare");
    // static constexpr uint32_t A_PLAYER_SOLAR_L7_HELIOS_LANCE=fnv1a32("player/solar/L7_Helios_Lance");
    // static constexpr uint32_t A_PLAYER_SOLAR_SURGE_L9_IR   = fnv1a32("player/solar/Surges/L9_Inner_Radiance");

    // Glacial examples (you can rename — the IDs just need to match client)
    static constexpr uint32_t A_PLAYER_GLACIAL_L1_FROST_NOVA = fnv1a32("player/glacial/L1_Frost_Nova");
    // Add more glacial here as you spec them…

} // namespace RiftAbilities
