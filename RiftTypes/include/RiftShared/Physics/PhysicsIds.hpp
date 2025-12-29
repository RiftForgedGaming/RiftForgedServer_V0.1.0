// include/RiftShared/Physics/PhysicsIds.hpp
#pragma once
#include <cstdint>
#include <cstdlib> // std::abort

#include "include/RiftShared/Ids.hpp" // RF::EntityID (expects .v u32)

namespace RF::Physics {



    // Top bit tags terrain EIDs; remaining 31 bits are payload.
    inline constexpr std::uint32_t kEidTerrainBit = 0x80000000u;
    inline constexpr std::uint32_t kEidPayloadMask = 0x7FFFFFFFu;

    // Reserve payload 0 and 1 (no sentinel value used).
    inline constexpr std::uint32_t kTerrainPayloadMin = 2u;

    // ---------------- Raw u32 helpers ----------------

    inline constexpr bool IsTerrainEidU32(std::uint32_t eid) noexcept {
        return (eid & kEidTerrainBit) != 0u;
    }

    inline constexpr std::uint32_t TerrainPayloadU32(std::uint32_t eid) noexcept {
        return (eid & kEidPayloadMask);
    }

    inline constexpr std::uint32_t MakeTerrainEidU32(std::uint32_t payload31) noexcept {
        payload31 &= kEidPayloadMask;
        if (payload31 < kTerrainPayloadMin) std::abort(); // reserve 0/1
        return (payload31 | kEidTerrainBit);
    }

    inline constexpr std::uint32_t MakeTerrainEidFromHashU32(std::uint32_t h) noexcept {
        constexpr std::uint32_t span =
            (kEidPayloadMask - (kTerrainPayloadMin - 1u)); // 2147483646
        const std::uint32_t payload = kTerrainPayloadMin + (h % span);
        return MakeTerrainEidU32(payload);
    }

    // ---------------- Back-compat overloads (u32) ----------------
    // These restore the old call sites: IsTerrainEid(eid.v), TerrainPayload(eid.v),
    // MakeTerrainEidFromHash(x) returning u32.

    inline constexpr bool IsTerrainEid(std::uint32_t eid) noexcept {
        return IsTerrainEidU32(eid);
    }

    inline constexpr std::uint32_t TerrainPayload(std::uint32_t eid) noexcept {
        return TerrainPayloadU32(eid);
    }

    inline constexpr std::uint32_t MakeTerrainEid(std::uint32_t payload31) noexcept {
        return MakeTerrainEidU32(payload31);
    }

    inline constexpr std::uint32_t MakeTerrainEidFromHash(std::uint32_t h) noexcept {
        return MakeTerrainEidFromHashU32(h);
    }

    // ---------------- RF::EntityID helpers ----------------

    inline constexpr bool IsTerrainEid(RF::EntityID eid) noexcept {
        return IsTerrainEidU32(eid.v);
    }

    inline constexpr std::uint32_t TerrainPayload(RF::EntityID eid) noexcept {
        return TerrainPayloadU32(eid.v);
    }

    inline constexpr RF::EntityID AsEntityId(std::uint32_t bits) noexcept {
        // No implicit ctor in RF::EntityID, so set .v.
        RF::EntityID e = RF::kInvalidEID;
        e.v = bits;
        return e;
    }

    inline constexpr std::uint32_t AsU32(RF::EntityID eid) noexcept {
        return eid.v;
    }

    inline constexpr RF::EntityID MakeTerrainEidEid(std::uint32_t payload31) noexcept {
        return AsEntityId(MakeTerrainEidU32(payload31));
    }

    inline constexpr RF::EntityID MakeTerrainEidFromHashEid(std::uint32_t h) noexcept {
        return AsEntityId(MakeTerrainEidFromHashU32(h));
    }

    inline constexpr RF::EntityID RequireTerrainEid(RF::EntityID eid) noexcept {
        if (!IsTerrainEid(eid)) std::abort();
        return eid;
    }

    static_assert(sizeof(RF::EntityID::v) == 4, "PhysicsIds assumes RF::EntityID::v is 32-bit.");
    static_assert((RF::Physics::kEidTerrainBit& RF::Physics::kEidPayloadMask) == 0u, "Terrain bit must not overlap payload mask.");
    static_assert(RF::Physics::kTerrainPayloadMin >= 2u, "Payload 0/1 reserved.");

} // namespace RF::Physics
