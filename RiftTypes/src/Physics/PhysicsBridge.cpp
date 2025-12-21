// File: RiftTypes/src/Physics/PhysicsBridge.cpp (RiftPhys-rust)

#include "pch.h"
#include "../../include/RiftShared/Physics/PhysicsBridge.hpp"

#include <cmath> // std::sin, std::cos, std::atan2

namespace RF::Physics {

    // ---- small local helpers ----

    static RF::Vec3 RotateVecByQuat(const RF::Quaternion& q, const RF::Vec3& v) noexcept
    {
        // Assumes q is normalized (physics engines typically maintain this).
        // v' = v + 2*w*(q.xyz x v) + 2*(q.xyz x (q.xyz x v))
        const float qx = q.x, qy = q.y, qz = q.z, qw = q.w;

        const float tx = 2.0f * (qy * v.z - qz * v.y);
        const float ty = 2.0f * (qz * v.x - qx * v.z);
        const float tz = 2.0f * (qx * v.y - qy * v.x);

        const float cx = (qy * tz - qz * ty);
        const float cy = (qz * tx - qx * tz);
        const float cz = (qx * ty - qy * tx);

        return RF::Vec3{
            v.x + qw * tx + cx,
            v.y + qw * ty + cy,
            v.z + qw * tz + cz
        };
    }

    static RPhysQuat YawToRPhysQuat_Lossy(float yaw) noexcept
    {
        const float half = 0.5f * yaw;
        return RPhysQuat{ 0.0f, std::sin(half), 0.0f, std::cos(half) };
    }

    static float RPhysQuatToYaw_Lossy(const RPhysQuat& q) noexcept
    {
        const float siny_cosp = 2.0f * (q.w * q.y + q.x * q.z);
        const float cosy_cosp = 1.0f - 2.0f * (q.y * q.y + q.z * q.z);
        return std::atan2(siny_cosp, cosy_cosp);
    }

    // ---- RF <-> RPhys conversions ----

    RPhysVec3 ToRPhysVec3(const RF::Vec3& v) noexcept
    {
        return RPhysVec3{ v.x, v.y, v.z };
    }

    RF::Vec3 FromRPhysVec3(const RPhysVec3& v) noexcept
    {
        return RF::Vec3{ v.x, v.y, v.z };
    }

    RPhysQuat ToRPhysQuat(const RF::Quaternion& q) noexcept
    {
        return RPhysQuat{ q.x, q.y, q.z, q.w };
    }

    RF::Quaternion FromRPhysQuat(const RPhysQuat& q) noexcept
    {
        return RF::Quaternion{ q.x, q.y, q.z, q.w };
    }

    RPhysIsometry ToRPhysIso(const Pose& p) noexcept
    {
        RPhysIsometry iso{};
        iso.pos = ToRPhysVec3(p.position);
        iso.rot = ToRPhysQuat(p.rotation);
        return iso;
    }

    Pose FromRPhysIso(const RPhysIsometry& iso) noexcept
    {
        Pose p{};
        p.position = FromRPhysVec3(iso.pos);
        p.rotation = FromRPhysQuat(iso.rot);
        return p;
    }

    RPhysIsometry ToRPhysIsoYawOnly(const RF::Transform& t) noexcept
    {
        RPhysIsometry iso{};
        iso.pos = RPhysVec3{ t.px, t.py, t.pz };
        iso.rot = YawToRPhysQuat_Lossy(t.yaw);
        return iso;
    }

    RF::Transform FromRPhysIsoYawOnly(const RPhysIsometry& iso) noexcept
    {
        RF::Transform t{};
        t.px = iso.pos.x;
        t.py = iso.pos.y;
        t.pz = iso.pos.z;
        t.yaw = RPhysQuatToYaw_Lossy(iso.rot);
        return t;
    }

    RPhysVelocity ToRPhysVelocity(const Velocity& v) noexcept
    {
        RPhysVelocity out{};
        out.lin = ToRPhysVec3(v.linear);
        out.ang = ToRPhysVec3(v.angular);
        return out;
    }

    Velocity FromRPhysVelocity(const RPhysVelocity& v) noexcept
    {
        Velocity out{};
        out.linear = FromRPhysVec3(v.lin);
        out.angular = FromRPhysVec3(v.ang);
        return out;
    }

    RPhysMaterial ToRPhysMaterial(const MaterialDesc& d) noexcept
    {
        RPhysMaterial mat{};
        mat.mu_static = d.mu_static;
        mat.mu_dynamic = d.mu_dynamic;
        mat.restitution = d.restitution;
        return mat;
    }

    RPhysMaterial ToRPhysMaterial(MaterialId id) noexcept
    {
        // Convenience shim. If you want the bridge testable, don't use this overload.
        const MaterialDesc& d = MaterialTable::Instance().Get(id);
        return ToRPhysMaterial(d);
    }

    // ---- pivot/CoM helpers ----

    Pose PivotToCom(const Pose& pivotPose, const RF::Vec3& centerOffsetLocal) noexcept
    {
        Pose out = pivotPose;
        const RF::Vec3 offsW = RotateVecByQuat(pivotPose.rotation, centerOffsetLocal);
        out.position = RF::Vec3{ pivotPose.position.x + offsW.x, pivotPose.position.y + offsW.y, pivotPose.position.z + offsW.z };
        return out;
    }

    Pose ComToPivot(const Pose& comPose, const RF::Vec3& centerOffsetLocal) noexcept
    {
        Pose out = comPose;
        const RF::Vec3 offsW = RotateVecByQuat(comPose.rotation, centerOffsetLocal);
        out.position = RF::Vec3{ comPose.position.x - offsW.x, comPose.position.y - offsW.y, comPose.position.z - offsW.z };
        return out;
    }

    // ---- body creation helpers ----

    static void FillZeroVel(RPhysVelocity& v) noexcept
    {
        v.lin = RPhysVec3{ 0.0f, 0.0f, 0.0f };
        v.ang = RPhysVec3{ 0.0f, 0.0f, 0.0f };
    }

    RPhysResult AddCapsuleBody(
        PhysWorld& world,
        const PhysicsSpawnDesc& spawn,
        float                    radius,
        float                    halfHeight,
        float                    mass,
        const MaterialDesc& mat,
        bool                     dynamic,
        std::uint32_t            userTag,
        BodyId& outBodyId
    ) noexcept
    {
        outBodyId = kInvalidBodyId;

        // Convert pivot pose -> CoM pose explicitly
        Pose pivotPose{ spawn.position, spawn.rotation };
        const Pose comPose = PivotToCom(pivotPose, spawn.centerOffsetLocal);

        RPhysCapsuleBodyDesc desc{};
        desc.pose = ToRPhysIso(comPose);
        FillZeroVel(desc.vel);
        desc.radius = radius;
        desc.half_height = halfHeight;
        desc.mass = mass;
        desc.body_type = dynamic ? RPHYS_BODY_DYNAMIC : RPHYS_BODY_STATIC;
        desc.material = ToRPhysMaterial(mat);
        desc.user_tag = userTag;

        return world.AddCapsule(desc, outBodyId);
    }

    RPhysResult AddBoxBody(
        PhysWorld& world,
        const PhysicsSpawnDesc& spawn,
        const RF::Vec3& halfExtents,
        float                    mass,
        const MaterialDesc& mat,
        bool                     dynamic,
        std::uint32_t            userTag,
        BodyId& outBodyId
    ) noexcept
    {
        outBodyId = kInvalidBodyId;

        Pose pivotPose{ spawn.position, spawn.rotation };
        const Pose comPose = PivotToCom(pivotPose, spawn.centerOffsetLocal);

        RPhysBoxBodyDesc desc{};
        desc.pose = ToRPhysIso(comPose);
        FillZeroVel(desc.vel);
        desc.hx = halfExtents.x;
        desc.hy = halfExtents.y;
        desc.hz = halfExtents.z;
        desc.mass = mass;
        desc.body_type = dynamic ? RPHYS_BODY_DYNAMIC : RPHYS_BODY_STATIC;
        desc.material = ToRPhysMaterial(mat);
        desc.user_tag = userTag;

        return world.AddBox(desc, outBodyId);
    }

    RPhysResult AddSphereBody(
        PhysWorld& world,
        const PhysicsSpawnDesc& spawn,
        float                    radius,
        float                    mass,
        const MaterialDesc& mat,
        bool                     dynamic,
        std::uint32_t            userTag,
        BodyId& outBodyId
    ) noexcept
    {
        outBodyId = kInvalidBodyId;

        Pose pivotPose{ spawn.position, spawn.rotation };
        const Pose comPose = PivotToCom(pivotPose, spawn.centerOffsetLocal);

        RPhysSphereBodyDesc desc{};
        desc.pose = ToRPhysIso(comPose);
        FillZeroVel(desc.vel);
        desc.radius = radius;
        desc.mass = mass;
        desc.body_type = dynamic ? RPHYS_BODY_DYNAMIC : RPHYS_BODY_STATIC;
        desc.material = ToRPhysMaterial(mat);
        desc.user_tag = userTag;

        return world.AddSphere(desc, outBodyId);
    }

    RPhysResult AddCapsuleBody(
        PhysWorld& world,
        const PhysicsSpawnDesc& spawn,
        float                    radius,
        float                    halfHeight,
        float                    mass,
        MaterialId               matId,
        bool                     dynamic,
        std::uint32_t            userTag,
        BodyId& outBodyId
    ) noexcept
    {
        const MaterialDesc& d = MaterialTable::Instance().Get(matId);
        return AddCapsuleBody(world, spawn, radius, halfHeight, mass, d, dynamic, userTag, outBodyId);
    }

    RPhysResult AddBoxBody(
        PhysWorld& world,
        const PhysicsSpawnDesc& spawn,
        const RF::Vec3& halfExtents,
        float                    mass,
        MaterialId               matId,
        bool                     dynamic,
        std::uint32_t            userTag,
        BodyId& outBodyId
    ) noexcept
    {
        const MaterialDesc& d = MaterialTable::Instance().Get(matId);
        return AddBoxBody(world, spawn, halfExtents, mass, d, dynamic, userTag, outBodyId);
    }

    RPhysResult AddSphereBody(
        PhysWorld& world,
        const PhysicsSpawnDesc& spawn,
        float                    radius,
        float                    mass,
        MaterialId               matId,
        bool                     dynamic,
        std::uint32_t            userTag,
        BodyId& outBodyId
    ) noexcept
    {
        const MaterialDesc& d = MaterialTable::Instance().Get(matId);
        return AddSphereBody(world, spawn, radius, mass, d, dynamic, userTag, outBodyId);
    }

    RPhysResult RemoveBody(PhysWorld& world, BodyId body) noexcept
    {
        return world.RemoveBody(body);
    }

    // ---- state access ----

    RPhysResult GetPoseCom(const PhysWorld& world, BodyId body, Pose& outPose) noexcept
    {
        RPhysIsometry iso{};
        const RPhysResult r = world.GetPose(body, iso);
        if (r != RPHYS_OK) {
            outPose = Pose{}; // deterministic output on failure
            return r;
        }
        outPose = FromRPhysIso(iso);
        return RPHYS_OK;
    }

    RPhysResult SetPoseCom(PhysWorld& world, BodyId body, const Pose& pose) noexcept
    {
        const RPhysIsometry iso = ToRPhysIso(pose);
        return world.SetPose(body, iso);
    }

    RPhysResult GetPoseYawOnly(const PhysWorld& world, BodyId body, RF::Transform& out) noexcept
    {
        RPhysIsometry iso{};
        const RPhysResult r = world.GetPose(body, iso);
        if (r != RPHYS_OK) { out = RF::Transform{}; return r; }

#if defined(_MSC_VER)
#  pragma warning(push)
#  pragma warning(disable: 4996) // deprecated: yaw-only conversion
#endif
        out = FromRPhysIsoYawOnly(iso);
#if defined(_MSC_VER)
#  pragma warning(pop)
#endif
        return RPHYS_OK;
    }

    RPhysResult SetPoseYawOnly(PhysWorld& world, BodyId body, const RF::Transform& t) noexcept
    {
#if defined(_MSC_VER)
#  pragma warning(push)
#  pragma warning(disable: 4996)
#endif
        const RPhysIsometry iso = ToRPhysIsoYawOnly(t);
#if defined(_MSC_VER)
#  pragma warning(pop)
#endif
        return world.SetPose(body, iso);
    }

    RPhysResult GetVelocity(const PhysWorld& world, BodyId body, Velocity& out) noexcept
    {
        RPhysVelocity rv{};
        const RPhysResult r = world.GetVelocity(body, rv);
        if (r != RPHYS_OK) {
            out = Velocity{};
            return r;
        }
        out = FromRPhysVelocity(rv);
        return RPHYS_OK;
    }

    RPhysResult SetVelocity(PhysWorld& world, BodyId body, const Velocity& vel) noexcept
    {
        const RPhysVelocity rv = ToRPhysVelocity(vel);
        return world.SetVelocity(body, rv);
    }

    RPhysResult ApplyImpulse(PhysWorld& world, BodyId body, const RF::Vec3& impulse) noexcept
    {
        const RPhysVec3 rimp = ToRPhysVec3(impulse);
        return world.ApplyImpulse(body, rimp);
    }

    // ---- queries ----

    RPhysResult RaycastClosest(
        const PhysWorld& world,
        const RF::Vec3& origin,
        const RF::Vec3& dirUnit,
        float maxDist,
        RaycastHit& outHit,
        BodyId ignoreBody
    ) noexcept
    {
        outHit = RaycastHit{};

        RPhysRayQuery q{};
        RPhysRayHit   h{};

        q.origin = ToRPhysVec3(origin);
        q.dir = ToRPhysVec3(dirUnit);
        q.max_distance = maxDist;
        q.ignore_body = ignoreBody;

        const RPhysResult r = world.Raycast(q, h); // must be const method
        if (r != RPHYS_OK) return r;

        const bool hit = (h.hit == RPHYS_TRUE);
        outHit.hit = hit;
        outHit.body = hit ? h.body_id : 0u;
        outHit.fraction = hit ? h.fraction : 1.0f;
        outHit.point = hit ? FromRPhysVec3(h.point) : RF::Vec3{};
        outHit.normal = hit ? FromRPhysVec3(h.normal) : RF::Vec3{};
        return RPHYS_OK;
    }

    RPhysResult CapsuleSweepClosest(
        const PhysWorld& world,
        const RF::Vec3& from,
        const RF::Vec3& to,
        float radius,
        float halfHeight,
        CapsuleSweepHit& outHit,
        BodyId ignoreBody
    ) noexcept
    {
        outHit = CapsuleSweepHit{};

        RPhysCapsuleSweepQuery q{};
        RPhysCapsuleSweepHit   h{};

        q.from = ToRPhysVec3(from);
        q.to = ToRPhysVec3(to);
        q.radius = radius;
        q.half_height = halfHeight;
        q.ignore_body = ignoreBody;

        const RPhysResult r = world.CapsuleSweep(q, h); // must be const method
        if (r != RPHYS_OK) return r;

        const bool hit = (h.hit == RPHYS_TRUE);
        outHit.hit = hit;
        outHit.body = hit ? h.body_id : 0u;
        outHit.fraction = hit ? h.fraction : 1.0f;
        outHit.startedOverlapping = hit ? (h.started_overlapping == RPHYS_TRUE) : false;
        outHit.point = hit ? FromRPhysVec3(h.point) : RF::Vec3{};
        outHit.normal = hit ? FromRPhysVec3(h.normal) : RF::Vec3{};
        return RPHYS_OK;
    }

    RPhysResult GetPosePivot(
        const PhysWorld& world,
        BodyId body,
        const RF::Vec3& centerOffsetLocal,
        Pose& outPivotPose
    ) noexcept
    {
        RPhysIsometry isoCom{};
        const RPhysResult r = world.GetPose(body, isoCom);
        if (r != RPHYS_OK)
        {
            outPivotPose = Pose{}; // deterministic output on failure
            return r;
        }

        const Pose comPose = FromRPhysIso(isoCom);
        outPivotPose = ComToPivot(comPose, centerOffsetLocal);
        return RPHYS_OK;
    }

    RPhysResult SetPosePivot(
        PhysWorld& world,
        BodyId body,
        const RF::Vec3& centerOffsetLocal,
        const Pose& pivotPose
    ) noexcept
    {
        const Pose comPose = PivotToCom(pivotPose, centerOffsetLocal);
        const RPhysIsometry isoCom = ToRPhysIso(comPose);
        return world.SetPose(body, isoCom);
    }

} // namespace RF::Physics
