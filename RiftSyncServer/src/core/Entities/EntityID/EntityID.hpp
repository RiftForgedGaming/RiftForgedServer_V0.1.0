// EntityID.hpp
#pragma once
#include <cstdint>

namespace RF {
    // 0 is invalid. 24 bits index, 8 bits generation.
    struct EntityID {
        uint32_t v{ 0 };
        constexpr bool valid() const { return v != 0; }
        constexpr uint32_t index() const { return v & 0x00FFFFFFu; }
        constexpr uint8_t  gen()   const { return uint8_t(v >> 24); }
        static constexpr EntityID make(uint32_t index, uint8_t gen) {
            return EntityID{ (uint32_t(index & 0x00FFFFFFu) | (uint32_t(gen) << 24)) };
        }
        friend inline bool operator==(EntityID a, EntityID b) { return a.v == b.v; }
        friend inline bool operator!=(EntityID a, EntityID b) { return a.v != b.v; }
    };

    inline constexpr EntityID kInvalidEID{};
}
