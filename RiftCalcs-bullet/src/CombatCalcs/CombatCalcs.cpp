#include "pch.h"
#include "../../include/CombatCalcs/CombatCalcs.hpp"

#include "../../include/PhysicsCalcs/PhysicsCalcs.hpp"
#include "include/RiftShard-bullet/ShardWorld.hpp"

namespace RF::Calcs::Combat {

    static inline RF::Vec3 v3(float x, float y, float z) noexcept { return RF::Vec3{ x, y, z }; }
    static inline RF::Vec3 add(const RF::Vec3& a, const RF::Vec3& b) noexcept { return v3(a.x + b.x, a.y + b.y, a.z + b.z); }
    static inline RF::Vec3 mul(const RF::Vec3& a, float s) noexcept { return v3(a.x * s, a.y * s, a.z * s); }

    bool ResolveMeleePrimaryHit(
        const rshard::ShardWorld& shard,
        const MeleeSpec& spec,
        HitInfo& outHit,
        bool* outBlockedByWorld
    )
    {
        if (outBlockedByWorld) *outBlockedByWorld = false;

        const RF::Vec3 toW = add(spec.originW, mul(spec.forwardW, spec.range));

        RF::Calcs::Physics::Hit h{};
        const bool ok = RF::Calcs::Physics::CapsuleSweepWorld(
            shard,
            RF::Calcs::Physics::CapsuleSweepDesc{
                spec.originW,
                toW,
                spec.radius,
                spec.halfHeight,
                spec.attackerEid,
                spec.allowedPenetration
            },
            h
        );

        if (!ok) return false;

        outHit.kind = h.kind;
        outHit.eid = h.eid;
        outHit.pointW = h.pointW;
        outHit.normalW = h.normalW;
        outHit.fraction = h.fraction;

        if (h.kind == RF::Calcs::Physics::HitKind::Terrain) {
            if (outBlockedByWorld) *outBlockedByWorld = true;
            return false;
        }

        return h.kind == RF::Calcs::Physics::HitKind::Entity;
    }

    void FilterConeCandidates(
        const RF::Vec3& originW,
        const RF::Vec3& forwardW_unit,
        float maxDist,
        float halfAngleRad,
        const Candidate* candidates,
        std::size_t candidateCount,
        std::vector<RF::EntityID>& outEids,
        RF::EntityID ignoreEid,
        bool planar
    )
    {
        outEids.clear();
        outEids.reserve(candidateCount);

        for (std::size_t i = 0; i < candidateCount; ++i) {
            const Candidate& c = candidates[i];
            if (!c.eid.valid()) continue;
            if (ignoreEid.valid() && c.eid == ignoreEid) continue;

            const bool inside = planar
                ? RF::Calcs::Physics::ConeTestXZ(originW, forwardW_unit, c.posW, maxDist, halfAngleRad)
                : RF::Calcs::Physics::ConeTest3D(originW, forwardW_unit, c.posW, maxDist, halfAngleRad);

            if (inside) outEids.push_back(c.eid);
        }
    }

    RF::Vec3 ComputeKnockbackImpulse(const KnockbackSpec& kb) noexcept
    {
        return RF::Calcs::Physics::KnockbackImpulse(kb.fromW, kb.toW, kb.magnitude, kb.upBias);
    }

    bool ComputeProjectileV0(
        const ProjectileSpec& spec,
        RF::Vec3& outV0W,
        float* outTime
    ) noexcept
    {
        if (spec.speed <= 1e-6f) return false;

        if (!spec.ballistic) {
            outV0W = mul(spec.aimDirW, spec.speed);
            if (outTime) *outTime = 0.0f;
            return true;
        }

        RF::Calcs::Physics::BallisticSolution sol{};
        if (!RF::Calcs::Physics::SolveBallisticArc(spec.startW, spec.targetW, spec.speed, spec.gravityMag, spec.highArc, sol))
            return false;

        outV0W = sol.v0W;
        if (outTime) *outTime = sol.time;
        return true;
    }

} // namespace RF::Calcs::Combat
