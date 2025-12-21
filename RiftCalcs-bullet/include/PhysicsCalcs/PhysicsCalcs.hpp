// File: RiftCalcs/include/PhysicsCalcs.hpp

#pragma once
#include <cstdint>
#include <optional>

#include "include/RiftShared/Math.hpp"
#include "include/RiftShared/Ids.hpp"
#include "include/RiftShared/Physics/PhysicsIds.hpp"

namespace RF::Calcs::PhysicsQuery {

    enum class HitKind : std::uint8_t {
        None = 0,
        Terrain,
        Entity
    };

    struct Hit {
        HitKind      kind{ HitKind::None };
        RF::EntityID entity{};          // valid if kind==Entity
        std::uint32_t physEid{ 0 };     // raw physics EID (terrain or entity)
        float        fraction{ 1.0f };  // [0..1] along segment/sweep
        RF::Vec3     pointW{};
        RF::Vec3     normalW{};
    };

    struct RayDesc {
        RF::Vec3     fromW{};
        RF::Vec3     toW{};
        RF::EntityID ignore{};          // invalid => no ignore
        std::uint32_t mask{ 0 };        // optional: backend may ignore (fine)
    };

    struct CapsuleSweepDesc {
        RF::Vec3     fromW{};
        RF::Vec3     toW{};
        float        radius{ 0.35f };
        float        halfHeight{ 0.75f };
        float        allowedPenetration{ 0.02f };
        RF::EntityID ignore{};
        std::uint32_t mask{ 0 };
    };

    class IPhysicsQueryWorld {
    public:
        virtual ~IPhysicsQueryWorld() = default;

        // World origin (absolute) used by the backend to convert W <-> P.
        virtual RF::Vec3 originW() const noexcept = 0;

        // Physics queries in world-space.
        virtual bool Raycast(const RayDesc& desc, Hit& out) const noexcept = 0;
        virtual bool CapsuleSweep(const CapsuleSweepDesc& desc, Hit& out) const noexcept = 0;

        // Map physics EID -> game entity (if any). Terrain returns nullopt.
        virtual std::optional<RF::EntityID> TryResolveEntity(std::uint32_t physEid) const noexcept = 0;
    };

} // namespace RF::Calcs::PhysicsQuery
