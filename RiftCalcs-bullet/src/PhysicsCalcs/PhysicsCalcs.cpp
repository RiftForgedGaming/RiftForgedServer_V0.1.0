#include "pch.h"
#include "../../include/PhysicsCalcs/PhysicsCalcs.hpp"

#include <algorithm>
#include "include/RiftShard-bullet/ShardWorld.hpp"

namespace RF::Calcs::Physics {

    static inline RF::Vec3 v3(float x, float y, float z) noexcept { return RF::Vec3{ x, y, z }; }
    static inline RF::Vec3 add(const RF::Vec3& a, const RF::Vec3& b) noexcept { return v3(a.x + b.x, a.y + b.y, a.z + b.z); }
    static inline RF::Vec3 sub(const RF::Vec3& a, const RF::Vec3& b) noexcept { return v3(a.x - b.x, a.y - b.y, a.z - b.z); }
    static inline RF::Vec3 mul(const RF::Vec3& a, float s) noexcept { return v3(a.x * s, a.y * s, a.z * s); }

    static inline float dot3(const RF::Vec3& a, const RF::Vec3& b) noexcept { return a.x * b.x + a.y * b.y + a.z * b.z; }
    static inline float len3_sq(const RF::Vec3& v) noexcept { return dot3(v, v); }
    static inline float len3(const RF::Vec3& v) noexcept { return std::sqrt(std::max(0.0f, len3_sq(v))); }
    static inline RF::Vec3 norm3(const RF::Vec3& v) noexcept {
        const float l = len3(v);
        if (l <= 1e-8f) return v3(0, 0, 0);
        return mul(v, 1.0f / l);
    }

    static inline std::uint32_t ToShardIgnore(RF::EntityID eid) noexcept {
        return eid.valid() ? eid.v : 0u;
    }

    static inline void FromShardHit(const rshard::RaycastWorldHit& h, Hit& out) noexcept {
        out.fraction = h.fraction;
        out.pointW = h.pointW;
        out.normalW = h.normalW;

        if (!h.hit) {
            out.kind = HitKind::None;
            out.eid = RF::kInvalidEID;
            return;
        }

        if (h.eid == rshard::kEidTerrain) {
            out.kind = HitKind::Terrain;
            out.eid = RF::kInvalidEID;
            return;
        }

        if (h.eid == rshard::kEidInvalid) {
            out.kind = HitKind::None;
            out.eid = RF::kInvalidEID;
            return;
        }

        out.kind = HitKind::Entity;
        out.eid = RF::EntityID{ h.eid };
    }

    static inline void FromShardHit(const rshard::CapsuleSweepWorldHit& h, Hit& out) noexcept {
        out.fraction = h.fraction;
        out.pointW = h.pointW;
        out.normalW = h.normalW;

        if (!h.hit) {
            out.kind = HitKind::None;
            out.eid = RF::kInvalidEID;
            return;
        }

        if (h.eid == rshard::kEidTerrain) {
            out.kind = HitKind::Terrain;
            out.eid = RF::kInvalidEID;
            return;
        }

        if (h.eid == rshard::kEidInvalid) {
            out.kind = HitKind::None;
            out.eid = RF::kInvalidEID;
            return;
        }

        out.kind = HitKind::Entity;
        out.eid = RF::EntityID{ h.eid };
    }

    bool RaycastWorld(const rshard::ShardWorld& world, const RayDesc& desc, Hit& outHit) noexcept
    {
        const RF::Vec3 d = sub(desc.toW, desc.fromW);
        const float dist = len3(d);
        if (dist <= 1e-6f) return false;

        rshard::RaycastWorldQuery q{};
        q.originW = desc.fromW;
        q.dirUnitW = mul(d, 1.0f / dist);
        q.maxDist = dist;
        q.ignoreEid = ToShardIgnore(desc.ignoreEid);

        rshard::RaycastWorldHit h{};
        const bool ok = world.raycastWorld(q, h);
        if (!ok) return false;

        FromShardHit(h, outHit);
        return outHit.kind != HitKind::None;
    }

    bool CapsuleSweepWorld(const rshard::ShardWorld& world, const CapsuleSweepDesc& desc, Hit& outHit) noexcept
    {
        rshard::CapsuleSweepWorldQuery q{};
        q.fromW = desc.fromW;
        q.toW = desc.toW;
        q.radius = desc.radius;
        q.halfHeight = desc.halfHeight;
        q.ignoreEid = ToShardIgnore(desc.ignoreEid);
        q.allowedPenetration = desc.allowedPenetration;

        rshard::CapsuleSweepWorldHit h{};
        const bool ok = world.capsuleSweepWorld(q, h);
        if (!ok) return false;

        FromShardHit(h, outHit);
        return outHit.kind != HitKind::None;
    }

    bool ConeTest3D(
        const RF::Vec3& originW,
        const RF::Vec3& forwardW_unit,
        const RF::Vec3& targetW,
        float maxDist,
        float halfAngleRad,
        float* outDist,
        float* outCos
    ) noexcept
    {
        const RF::Vec3 toT = sub(targetW, originW);
        const float d = len3(toT);
        if (outDist) *outDist = d;
        if (d > maxDist) return false;

        const RF::Vec3 dir = (d > 1e-8f) ? mul(toT, 1.0f / d) : v3(0, 0, 0);
        const float c = dot3(dir, forwardW_unit);
        if (outCos) *outCos = c;

        const float cMin = std::cos(std::max(0.0f, halfAngleRad));
        return c >= cMin;
    }

    bool ConeTestXZ(
        const RF::Vec3& originW,
        const RF::Vec3& forwardW_unit,
        const RF::Vec3& targetW,
        float maxDist,
        float halfAngleRad,
        float* outDistXZ,
        float* outCos
    ) noexcept
    {
        const RF::Vec3 toT = sub(targetW, originW);
        const RF::Vec3 toT_xz = v3(toT.x, 0.0f, toT.z);
        const float d = len3(toT_xz);
        if (outDistXZ) *outDistXZ = d;
        if (d > maxDist) return false;

        const RF::Vec3 f_xz = norm3(v3(forwardW_unit.x, 0.0f, forwardW_unit.z));
        const RF::Vec3 dir = (d > 1e-8f) ? mul(toT_xz, 1.0f / d) : v3(0, 0, 0);

        const float c = dot3(dir, f_xz);
        if (outCos) *outCos = c;

        const float cMin = std::cos(std::max(0.0f, halfAngleRad));
        return c >= cMin;
    }

    bool SnapToGround(
        const rshard::ShardWorld& world,
        const SnapToGroundDesc& desc,
        RF::Vec3& outSnappedPosW,
        RF::Vec3* outGroundNormalW
    ) noexcept
    {
        const RF::Vec3 up = v3(0.0f, 1.0f, 0.0f);
        const RF::Vec3 fromW = add(desc.posW, mul(up, std::max(0.0f, desc.probeUp)));
        const RF::Vec3 toW = sub(desc.posW, mul(up, std::max(0.0f, desc.probeDown)));

        Hit h{};
        if (!RaycastWorld(world, RayDesc{ fromW, toW, desc.ignoreEid }, h)) return false;

        outSnappedPosW = h.pointW;
        if (outGroundNormalW) *outGroundNormalW = h.normalW;
        return true;
    }

    float YawFromForwardXZ(const RF::Vec3& forwardW) noexcept
    {
        const RF::Vec3 f = norm3(v3(forwardW.x, 0.0f, forwardW.z));
        if (len3_sq(f) <= 1e-8f) return 0.0f;
        return std::atan2(f.x, f.z);
    }

    RF::Vec3 ForwardFromYawXZ(float yawRad) noexcept
    {
        const float s = std::sin(yawRad);
        const float c = std::cos(yawRad);
        return v3(s, 0.0f, c);
    }

    RF::Vec3 KnockbackDir(const RF::Vec3& fromW, const RF::Vec3& toW, float upBias) noexcept
    {
        RF::Vec3 d = sub(toW, fromW);
        d.y += upBias;
        return norm3(d);
    }

    RF::Vec3 ImpulseFromDirMag(const RF::Vec3& dir_unit, float magnitude) noexcept
    {
        return mul(dir_unit, magnitude);
    }

    RF::Vec3 KnockbackImpulse(const RF::Vec3& fromW, const RF::Vec3& toW, float magnitude, float upBias) noexcept
    {
        return ImpulseFromDirMag(KnockbackDir(fromW, toW, upBias), magnitude);
    }

    bool SolveBallisticArc(
        const RF::Vec3& startW,
        const RF::Vec3& targetW,
        float speed,
        float gravityMag,
        bool highArc,
        BallisticSolution& out
    ) noexcept
    {
        out = BallisticSolution{};
        out.highArc = highArc;

        if (speed <= 1e-6f) return false;

        if (gravityMag <= 1e-6f) {
            const RF::Vec3 dir = norm3(sub(targetW, startW));
            out.v0W = mul(dir, speed);
            out.time = len3(sub(targetW, startW)) / speed;
            return true;
        }

        const RF::Vec3 delta = sub(targetW, startW);
        const float dx = delta.x, dz = delta.z, dy = delta.y;

        const float distXZ = std::sqrt(std::max(0.0f, dx * dx + dz * dz));
        if (distXZ <= 1e-6f) return false;

        const float v2 = speed * speed;
        const float g = gravityMag;

        const float inner = (v2 * v2) - g * (g * distXZ * distXZ + 2.0f * dy * v2);
        if (inner < 0.0f) return false;

        const float root = std::sqrt(std::max(0.0f, inner));
        const float denom = g * distXZ;

        const float tanTheta = highArc ? (v2 + root) / denom
            : (v2 - root) / denom;

        const float cosTheta = 1.0f / std::sqrt(1.0f + tanTheta * tanTheta);
        const float sinTheta = tanTheta * cosTheta;

        const RF::Vec3 dirXZ = norm3(v3(dx, 0.0f, dz));
        const RF::Vec3 vXZ = mul(dirXZ, speed * cosTheta);
        const RF::Vec3 vY = v3(0.0f, speed * sinTheta, 0.0f);

        out.v0W = add(vXZ, vY);
        out.time = distXZ / (speed * cosTheta);
        return true;
    }

} // namespace RF::Calcs::Physics
