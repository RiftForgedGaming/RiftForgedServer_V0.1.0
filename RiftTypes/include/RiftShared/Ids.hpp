// RiftTypes/include/RiftShared/Ids.hpp

#pragma once
#include <cstdint>

namespace RF {

    using ConnID = uint32_t;
    using Tick = uint64_t;
    using ClientID = uint32_t;
    using UserID = uint64_t;
    using CharID = uint64_t;

    using ZoneID = uint32_t;

    using AbilityID = uint32_t;  // hash of id_path or explicit numeric
    using StatusID = uint32_t;


    struct EntityID {
        uint32_t v{ 0 };
        constexpr bool valid() const noexcept { return v != 0; }
        constexpr uint32_t index() const noexcept { return v & 0x00FFFFFFu; }
        constexpr uint8_t gen() const noexcept { return uint8_t(v >> 24); }
        static constexpr EntityID make(uint32_t index, uint8_t gen) noexcept {
            return EntityID{ (uint32_t(index & 0x00FFFFFFu) | (uint32_t(gen) << 24)) };
        }
        friend constexpr bool operator==(EntityID a, EntityID b) noexcept { return a.v == b.v; }
        friend constexpr bool operator!=(EntityID a, EntityID b) noexcept { return a.v != b.v; }
    };

    inline constexpr EntityID kInvalidEID{};



} // namespace RF
