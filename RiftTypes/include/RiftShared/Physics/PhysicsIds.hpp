#pragma once
#include <cstdint>

namespace RF::Physics {

    inline constexpr std::uint32_t kEidTerrainBit = 0x80000000u;
    inline constexpr std::uint32_t kEidPayloadMask = 0x7FFFFFFFu;

    inline constexpr bool IsTerrainEid(std::uint32_t eid) noexcept {
        return (eid & kEidTerrainBit) != 0u;
    }

    inline constexpr std::uint32_t TerrainPayload(std::uint32_t eid) noexcept {
        return (eid & kEidPayloadMask);
    }

    inline constexpr std::uint32_t MakeTerrainEid(std::uint32_t payload31) noexcept {
        payload31 &= kEidPayloadMask;
        if (payload31 == 0) payload31 = 1;
        return (payload31 | kEidTerrainBit);
    }

} // namespace RF::Physics
