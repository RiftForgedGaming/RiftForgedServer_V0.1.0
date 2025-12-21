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

    // Canonical forward from yaw (radians), Y-up, Z-forward.
    // Adjust if your basis differs.
    Vec3 ForwardFromYaw(float yaw);

} // namespace RF::Calcs::Physics
