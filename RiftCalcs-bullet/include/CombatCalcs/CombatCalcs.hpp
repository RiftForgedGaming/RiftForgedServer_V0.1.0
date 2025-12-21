// File: RiftCalcs/include/CombatCalcs/CombatCalcs.hpp

#pragma once
#include <cstdint>
#include <vector>

#include "../../include/PhysicsCalcs/PhysicsCalcs.hpp"
#include "include/RiftShared/Math.hpp"
#include "include/RiftShared/Ids.hpp"

namespace rshard { struct ShardWorld; }

namespace RF::Calcs::Combat {

    struct Candidate {
        RF::EntityID eid{};
        RF::Vec3     posW{};
    };

    struct HitInfo {
        RF::Calcs::Physics::HitKind kind{ RF::Calcs::Physics::HitKind::None };
        RF::EntityID eid{};
        RF::Vec3     pointW{};
        RF::Vec3     normalW{};
        float        fraction{ 1.0f };
    };

    struct MeleeSpec {
        RF::EntityID attackerEid{};
        RF::Vec3     originW{};
        RF::Vec3     forwardW{};
        float        range{ 1.5f };
        float        radius{ 0.35f };
        float        halfHeight{ 0.75f };
        float        allowedPenetration{ 0.02f };
    };

    bool ResolveMeleePrimaryHit(
        const rshard::ShardWorld& shard,
        const MeleeSpec& spec,
        HitInfo& outHit,
        bool* outBlockedByWorld = nullptr
    );

    void FilterConeCandidates(
        const RF::Vec3& originW,
        const RF::Vec3& forwardW_unit,
        float maxDist,
        float halfAngleRad,
        const Candidate* candidates,
        std::size_t candidateCount,
        std::vector<RF::EntityID>& outEids,
        RF::EntityID ignoreEid = RF::kInvalidEID,
        bool planar = true
    );

    struct KnockbackSpec {
        RF::Vec3 fromW{};
        RF::Vec3 toW{};
        float    magnitude{ 0.0f };
        float    upBias{ 0.0f };
    };

    RF::Vec3 ComputeKnockbackImpulse(const KnockbackSpec& kb) noexcept;

    struct ProjectileSpec {
        RF::Vec3 startW{};
        RF::Vec3 aimDirW{};
        bool     ballistic{ false };
        RF::Vec3 targetW{};
        float    speed{ 0.0f };
        float    gravityMag{ 0.0f };
        bool     highArc{ false };
    };

    bool ComputeProjectileV0(
        const ProjectileSpec& spec,
        RF::Vec3& outV0W,
        float* outTime = nullptr
    ) noexcept;

} // namespace RF::Calcs::Combat
