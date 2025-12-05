#pragma once
#include <cstdint>

namespace RF {

    using ConnID = uint32_t;  // RiftNet connection handle
    struct EntityID {
        uint32_t v{ 0 };
        constexpr bool     valid() const { return v != 0; }
        constexpr uint32_t index() const { return v & 0x00FFFFFFu; }
        constexpr uint8_t  gen()   const { return uint8_t(v >> 24); }
        static constexpr EntityID make(uint32_t index, uint8_t gen) {
            return EntityID{ (uint32_t(index & 0x00FFFFFFu) | (uint32_t(gen) << 24)) };
        }
        friend inline bool operator==(EntityID a, EntityID b) { return a.v == b.v; }
        friend inline bool operator!=(EntityID a, EntityID b) { return a.v != b.v; }
    };

    inline constexpr EntityID kInvalidEID{};    using NetEntityID = uint32_t;  // what clients see on the wire

    using AbilityID = uint32_t;  // hash of id_path or explicit numeric
    using StatusID = uint32_t;
    using Tick = uint64_t;  // global sim tick

    using ClientID = uint32_t;
    using UserID = uint64_t;
    using ZoneID = uint32_t;
}
