// File: RiftTypes/include/PhysicsCalcs/PhysicsCalcs.hpp
#pragma once

#include "include/RiftShared/Entity.hpp"   // EntityID, Vec3
#include "include/RiftState/RiftState.hpp"

namespace rshard {
    class ShardWorld;
}

namespace RF::Calcs::Physics {

    struct RayHit {
        bool     hit{ false };
        EntityID target{};
        Vec3     pointMeters{};
    };

    struct CapsuleHit {
        bool     hit{ false };
        EntityID target{};
        Vec3     pointMeters{};
        float    fraction{ 1.0f };  // 0..1 along sweep
    };

    bool RaycastEntity(
        RF::RiftState& state,
        rshard::ShardWorld& shard,
        EntityID          originEntity,
        const Vec3& dirUnit,
        float             maxDist,
        RayHit& out
    );

    bool CapsuleSweepEntity(
        RF::RiftState& state,
        rshard::ShardWorld& shard,
        EntityID          originEntity,
        const Vec3& dirUnit,
        float             radius,
        float             halfHeight,
        float             maxDist,
        CapsuleHit& out
    );

    // Optional helper: canonical forward from yaw (leave as you had it if already defined)
    inline Vec3 ForwardFromYaw(float yaw);

} // namespace RF::Calcs::Physics
