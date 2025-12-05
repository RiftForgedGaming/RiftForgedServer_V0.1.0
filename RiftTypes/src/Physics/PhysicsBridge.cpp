// File: RiftTypes/src/Physics/PhysicsBridge.cpp
#include "pch.h"
#include "../../include/RiftShared/Physics/PhysicsBridge.hpp"

namespace RF::Physics {

    // --- RF <-> RPhys conversions ---

    RPhysVec3 ToRPhysVec3(const RF::Vec3& v)
    {
        RPhysVec3 out{};
        out.x = v.x;
        out.y = v.y;
        out.z = v.z;
        return out;
    }

    RF::Vec3 FromRPhysVec3(const RPhysVec3& v)
    {
        RF::Vec3 out{};
        out.x = v.x;
        out.y = v.y;
        out.z = v.z;
        return out;
    }

    RPhysQuat ToRPhysQuat(const RF::Quaternion& q)
    {
        RPhysQuat out{};
        out.x = q.x;
        out.y = q.y;
        out.z = q.z;
        out.w = q.w;
        return out;
    }

    RF::Quaternion FromRPhysQuat(const RPhysQuat& q)
    {
        RF::Quaternion out{};
        out.x = q.x;
        out.y = q.y;
        out.z = q.z;
        out.w = q.w;
        return out;
    }

    RPhysIsometry ToRPhysIso(const RF::Transform& t)
    {
        RPhysIsometry iso{};
        // assuming Transform has .pos and .rot
        iso.pos = ToRPhysVec3(t.pos);
        iso.rot = ToRPhysQuat(t.rot);
        return iso;
    }

    RF::Transform FromRPhysIso(const RPhysIsometry& iso)
    {
        RF::Transform t{};
        t.pos = FromRPhysVec3(iso.pos);
        t.rot = FromRPhysQuat(iso.rot);
        return t;
    }

    RPhysVelocity ToRPhysVelocity(const Velocity& v)
    {
        RPhysVelocity out{};
        out.lin = ToRPhysVec3(v.linear);
        out.ang = ToRPhysVec3(v.angular);
        return out;
    }

    Velocity FromRPhysVelocity(const RPhysVelocity& v)
    {
        Velocity out{};
        out.linear = FromRPhysVec3(v.lin);
        out.angular = FromRPhysVec3(v.ang);
        return out;
    }

    RPhysMaterial ToRPhysMaterial(MaterialId /*id*/)
    {
        RPhysMaterial mat{};
        mat.mu_static = 0.5f;
        mat.mu_dynamic = 0.5f;
        mat.restitution = 0.0f;
        return mat;
    }

    // --- body creation helpers ---

    BodyId AddCapsuleBody(
        PhysWorld& world,
        const RF::Transform& t,
        float                         radius,
        float                         halfHeight,
        float                         mass,
        const RF::Physics::MaterialId& mat,
        bool                          dynamic,
        std::uint32_t                 userTag
    )
    {
        RPhysCapsuleBodyDesc desc{};
        desc.pose = ToRPhysIso(t);
        desc.vel.lin = RPhysVec3{ 0.0f, 0.0f, 0.0f };
        desc.vel.ang = RPhysVec3{ 0.0f, 0.0f, 0.0f };
        desc.radius = radius;
        desc.half_height = halfHeight;
        desc.mass = mass;
        desc.body_type = dynamic ? RPHYS_BODY_DYNAMIC : RPHYS_BODY_STATIC;
        desc.material = ToRPhysMaterial(mat);
        desc.user_tag = userTag;

        return world.AddCapsule(desc);
    }

    BodyId AddBoxBody(
        PhysWorld& world,
        const RF::Transform& t,
        const RF::Vec3& halfExtents,
        float                         mass,
        const RF::Physics::MaterialId& mat,
        bool                          dynamic,
        std::uint32_t                 userTag
    )
    {
        RPhysBoxBodyDesc desc{};
        desc.pose = ToRPhysIso(t);
        desc.vel.lin = RPhysVec3{ 0.0f, 0.0f, 0.0f };
        desc.vel.ang = RPhysVec3{ 0.0f, 0.0f, 0.0f };
        desc.hx = halfExtents.x;
        desc.hy = halfExtents.y;
        desc.hz = halfExtents.z;
        desc.mass = mass;
        desc.body_type = dynamic ? RPHYS_BODY_DYNAMIC : RPHYS_BODY_STATIC;
        desc.material = ToRPhysMaterial(mat);
        desc.user_tag = userTag;

        return world.AddBox(desc);
    }

    BodyId AddSphereBody(
        PhysWorld& world,
        const RF::Transform& t,
        float                         radius,
        float                         mass,
        const RF::Physics::MaterialId& mat,
        bool                          dynamic,
        std::uint32_t                 userTag
    )
    {
        RPhysSphereBodyDesc desc{};
        desc.pose = ToRPhysIso(t);
        desc.vel.lin = RPhysVec3{ 0.0f, 0.0f, 0.0f };
        desc.vel.ang = RPhysVec3{ 0.0f, 0.0f, 0.0f };
        desc.radius = radius;
        desc.mass = mass;
        desc.body_type = dynamic ? RPHYS_BODY_DYNAMIC : RPHYS_BODY_STATIC;
        desc.material = ToRPhysMaterial(mat);
        desc.user_tag = userTag;

        return world.AddSphere(desc);
    }

    bool RemoveBody(PhysWorld& world, BodyId body)
    {
        return world.RemoveBody(body);
    }

    // --- state access ---

    bool GetPose(PhysWorld& world, BodyId body, RF::Transform& out)
    {
        RPhysIsometry iso{};
        if (!world.GetPose(body, iso))
            return false;

        out = FromRPhysIso(iso);
        return true;
    }

    bool SetPose(PhysWorld& world, BodyId body, const RF::Transform& t)
    {
        const RPhysIsometry iso = ToRPhysIso(t);
        return world.SetPose(body, iso);
    }

    bool GetVelocity(PhysWorld& world, BodyId body, Velocity& out)
    {
        RPhysVelocity rv{};
        if (!world.GetVelocity(body, rv))
            return false;

        out = FromRPhysVelocity(rv);
        return true;
    }

    bool SetVelocity(PhysWorld& world, BodyId body, const Velocity& vel)
    {
        const RPhysVelocity rv = ToRPhysVelocity(vel);
        return world.SetVelocity(body, rv);
    }

    void ApplyImpulse(PhysWorld& world, BodyId body, const RF::Vec3& impulse)
    {
        const RPhysVec3 rimp = ToRPhysVec3(impulse);
        (void)world.ApplyImpulse(body, rimp);
    }

    // --- queries ---

    bool RaycastClosest(
        PhysWorld& world,
        const RF::Vec3& origin,
        const RF::Vec3& dirUnit,
        float           maxDist,
        RaycastHit& outHit,
        BodyId          ignoreBody
    )
    {
        RPhysRayQuery q{};
        RPhysRayHit   h{};

        q.origin = ToRPhysVec3(origin);
        q.dir = ToRPhysVec3(dirUnit);
        q.max_distance = maxDist;
        q.ignore_body = ignoreBody;

        const bool hit = world.Raycast(q, h);

        outHit.hit = hit;
        if (!hit) {
            outHit.body = 0;
            outHit.fraction = 1.0f;
            outHit.point = RF::Vec3{};
            outHit.normal = RF::Vec3{};
            return false;
        }

        outHit.body = h.body_id;
        outHit.fraction = h.fraction;
        outHit.point = FromRPhysVec3(h.point);
        outHit.normal = FromRPhysVec3(h.normal);
        return true;
    }

    bool CapsuleSweepClosest(
        PhysWorld& world,
        const RF::Vec3& from,
        const RF::Vec3& to,
        float             radius,
        float             halfHeight,
        CapsuleSweepHit& outHit,
        BodyId            ignoreBody
    )
    {
        RPhysCapsuleSweepQuery q{};
        RPhysCapsuleSweepHit   h{};

        q.from = ToRPhysVec3(from);
        q.to = ToRPhysVec3(to);
        q.radius = radius;
        q.half_height = halfHeight;
        q.ignore_body = ignoreBody;

        const bool hit = world.CapsuleSweep(q, h);

        outHit.hit = hit;
        if (!hit) {
            outHit.body = 0;
            outHit.fraction = 1.0f;
            outHit.startedOverlapping = false;
            outHit.point = RF::Vec3{};
            outHit.normal = RF::Vec3{};
            return false;
        }

        outHit.body = h.body_id;
        outHit.fraction = h.fraction;
        outHit.startedOverlapping = (h.started_overlapping != 0);
        outHit.point = FromRPhysVec3(h.point);
        outHit.normal = FromRPhysVec3(h.normal);
        return true;
    }

} // namespace RF::Physics
