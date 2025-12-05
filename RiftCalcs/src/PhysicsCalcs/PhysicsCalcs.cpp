// File: RiftTypes/src/PhysicsCalcs/PhysicsCalcs.cpp
#include "pch.h"
#include "../../include/PhysicsCalcs/PhysicsCalcs.hpp"

#include <cmath>
#include "include/RiftShared/Ids.hpp"
#include "include/RiftShared/Math.hpp"                 // RF::Transform, RF::Vec3
#include "include/RiftShard/ShardWorld.hpp"

namespace RF::Calcs::Physics {

    using RF::Vec3;
    using RF::Transform;
    using RF::EntityID;
    using rshard::ShardWorld;

    using rshard::RaycastWorldQuery;
    using rshard::RaycastWorldHit;
    using rshard::CapsuleSweepWorldQuery;
    using rshard::CapsuleSweepWorldHit;

    // Get world-space position of an entity from RiftState
    static bool GetEntityPosition(
        RF::RiftState& state,
        EntityID       id,
        Vec3& outPos)
    {
        Transform xf{};
        if (!state.get_transform(id, xf))
            return false;

        // Transform uses px/py/pz
        outPos = Vec3{ xf.px, xf.py, xf.pz };
        return true;
    }

    static Vec3 Normalize(const Vec3& v)
    {
        const float lenSq = v.x * v.x + v.y * v.y + v.z * v.z;
        if (lenSq <= 0.0f)
            return Vec3{ 0.0f, 0.0f, 0.0f };

        const float inv = 1.0f / std::sqrt(lenSq);
        return Vec3{ v.x * inv, v.y * inv, v.z * inv };
    }

    bool RaycastEntity(
        RF::RiftState& state,
        ShardWorld& shard,
        EntityID       originEntity,
        const Vec3& dirUnit,
        float          maxDist,
        RayHit& out)
    {
        out = RayHit{};

        Vec3 origin{};
        if (!GetEntityPosition(state, originEntity, origin))
            return false;

        Vec3 dir = Normalize(dirUnit);
        const float lenSq = dir.x * dir.x + dir.y * dir.y + dir.z * dir.z;
        if (lenSq <= 0.0f)
            return false;

        RaycastWorldQuery q{};
        q.originW = origin;
        q.dirUnitW = dir;
        q.maxDist = maxDist;
        q.ignoreEid = originEntity.v;  // real EntityID backing value

        RaycastWorldHit hit{};
        if (!shard.raycastWorld(q, hit))
            return false;
        if (!hit.hit)
            return false;

        out.hit = true;
        out.target = EntityID{ hit.eid };   // reconstruct struct from backing u32
        out.pointMeters = hit.pointW;
        return true;
    }

    bool CapsuleSweepEntity(
        RF::RiftState& state,
        ShardWorld& shard,
        EntityID       originEntity,
        const Vec3& dirUnit,
        float          radius,
        float          halfHeight,
        float          maxDist,
        CapsuleHit& out)
    {
        out = CapsuleHit{};

        Vec3 origin{};
        if (!GetEntityPosition(state, originEntity, origin))
            return false;

        Vec3 dir = Normalize(dirUnit);
        const float lenSq = dir.x * dir.x + dir.y * dir.y + dir.z * dir.z;
        if (lenSq <= 0.0f)
            return false;

        Vec3 to{
            origin.x + dir.x * maxDist,
            origin.y + dir.y * maxDist,
            origin.z + dir.z * maxDist
        };

        CapsuleSweepWorldQuery q{};
        q.fromW = origin;
        q.toW = to;
        q.radius = radius;
        q.halfHeight = halfHeight;
        q.ignoreEid = originEntity.v;   // again, backing u32

        CapsuleSweepWorldHit hit{};
        if (!shard.capsuleSweepWorld(q, hit))
            return false;
        if (!hit.hit)
            return false;

        out.hit = true;
        out.target = EntityID{ hit.eid };
        out.pointMeters = hit.pointW;
        out.fraction = hit.fraction;
        return true;
    }

} // namespace RF::Calcs::Physics
