// File: RiftPhysicsBridge/src/PhysicsBridge-bullet.cpp

#include "include/RiftPhysicsBridge-bullet/PhysicsBridge-bullet.hpp"
#include <cmath>
#include <algorithm>

using RF::Physics::MaterialId;
using RF::Physics::MaterialDesc;
using RF::Physics::MaterialTable;

namespace RF::PhysicsBullet {

    Pose ToBulletPoseYawOnly(const RF::Transform& t) noexcept {
        return Pose{ t.px, t.py, t.pz, t.yaw };
    }

    RF::Transform FromBulletPoseYawOnly(const Pose& p) noexcept {
        RF::Transform t{};
        t.px = p.px; t.py = p.py; t.pz = p.pz;
        t.yaw = p.yaw;
        return t;
    }

    float QuaternionToYaw_Lossy(const RF::Quaternion& q) noexcept
    {
        // yaw around Z from quaternion (lossy by design)
        const float siny_cosp = 2.0f * (q.w * q.z + q.x * q.y);
        const float cosy_cosp = 1.0f - 2.0f * (q.y * q.y + q.z * q.z);
        return std::atan2(siny_cosp, cosy_cosp);
    }

    RF::Vec3 RotateZ(const RF::Vec3& v, float yaw) noexcept
    {
        const float c = std::cos(yaw);
        const float s = std::sin(yaw);
        return RF::Vec3{
            c * v.x - s * v.y,
            s * v.x + c * v.y,
            v.z
        };
    }

    Pose PivotToCenterYawOnly(const PhysicsSpawnDesc& spawn) noexcept
    {
        const RF::Vec3 offsW = RotateZ(spawn.centerOffsetLocal, spawn.yaw);
        Pose p{};
        p.px = spawn.position.x + offsW.x;
        p.py = spawn.position.y + offsW.y;
        p.pz = spawn.position.z + offsW.z;
        p.yaw = spawn.yaw;
        return p;
    }

    static RiftPhys::PhysMaterial MatFromId(MaterialId id) noexcept
    {
        const MaterialDesc& d = MaterialTable::Instance().Get(id);
        RiftPhys::PhysMaterial m{};
        m.friction = d.mu_dynamic;
        m.restitution = d.restitution;
        return m;
    }

    bool CreateStaticHeightfield(
        RiftPhys::IRiftPhysics& phys,
        EID eid,
        const RiftPhys::HeightfieldInfo& hf,
        const RF::Vec3& originOrTileSpace,
        RiftPhys::PhysMaterial mat
    ) noexcept
    {
        // Your Bullet backend has a dedicated create_heightfield path.
        // Also: prefer caller-provided mat, but if they pass default {}, use hf.mat (already in hf).
        RiftPhys::HeightfieldInfo local = hf;
        if (mat.friction != 0.0f || mat.restitution != 0.0f) {
            local.mat = mat;
        }

        RiftPhys::Pose p{};
        p.px = originOrTileSpace.x;
        p.py = originOrTileSpace.y;
        p.pz = originOrTileSpace.z;
        p.yaw = 0.0f;

        return phys.create_heightfield(eid, local, p) != 0;
    }

    bool CreateCapsuleBody(
        RiftPhys::IRiftPhysics& phys,
        EID eid,
        const PhysicsSpawnDesc& spawn,
        float radius,
        float height,
        float mass,
        MaterialId matId,
        bool dynamic,
        bool kinematic,
        bool ccd
    ) noexcept
    {
        RiftPhys::RigidBodyDesc rb{};
        rb.dynamic = dynamic;
        rb.mass = mass;
        rb.kinematic = kinematic;
        rb.ccd = ccd;

        rb.shape.kind = RiftPhys::ShapeKind::Capsule;
        rb.shape.x = radius;
        rb.shape.y = height; // cylinder height between hemispheres (Bullet convention)
        rb.shape.mat = MatFromId(matId);

        const Pose center = PivotToCenterYawOnly(spawn);
        return phys.create_body(eid, rb, center) != 0;
    }

    bool CreateBoxBody(
        RiftPhys::IRiftPhysics& phys,
        EID eid,
        const PhysicsSpawnDesc& spawn,
        const RF::Vec3& halfExtents,
        float mass,
        MaterialId matId,
        bool dynamic,
        bool kinematic,
        bool ccd
    ) noexcept
    {
        RiftPhys::RigidBodyDesc rb{};
        rb.dynamic = dynamic;
        rb.mass = mass;
        rb.kinematic = kinematic;
        rb.ccd = ccd;

        rb.shape.kind = RiftPhys::ShapeKind::Box;
        rb.shape.x = halfExtents.x;
        rb.shape.y = halfExtents.y;
        rb.shape.z = halfExtents.z;
        rb.shape.mat = MatFromId(matId);

        const Pose center = PivotToCenterYawOnly(spawn);
        return phys.create_body(eid, rb, center) != 0;
    }

    bool CreateSphereBody(
        RiftPhys::IRiftPhysics& phys,
        EID eid,
        const PhysicsSpawnDesc& spawn,
        float radius,
        float mass,
        MaterialId matId,
        bool dynamic,
        bool kinematic,
        bool ccd
    ) noexcept
    {
        RiftPhys::RigidBodyDesc rb{};
        rb.dynamic = dynamic;
        rb.mass = mass;
        rb.kinematic = kinematic;
        rb.ccd = ccd;

        rb.shape.kind = RiftPhys::ShapeKind::Sphere;
        rb.shape.x = radius;
        rb.shape.mat = MatFromId(matId);

        const Pose center = PivotToCenterYawOnly(spawn);
        return phys.create_body(eid, rb, center) != 0;
    }

    void DestroyEntity(RiftPhys::IRiftPhysics& phys, EID eid) noexcept
    {
        if (eid) phys.destroy(eid);
    }

    bool GetPose(RiftPhys::IRiftPhysics& phys, EID eid, Pose& out) noexcept
    {
        if (!eid) { out = Pose{}; return false; }
        return phys.get_pose(eid, out);
    }

    void SetPoseKinematic(RiftPhys::IRiftPhysics& phys, EID eid, const Pose& p) noexcept
    {
        if (eid) phys.set_pose_kinematic(eid, p);
    }

    void SetVelocity(RiftPhys::IRiftPhysics& phys, EID eid, const RF::Vec3& v) noexcept
    {
        if (eid) phys.set_velocity(eid, v.x, v.y, v.z);
    }

    bool RaycastClosest(
        RiftPhys::IRiftPhysics& phys,
        const RF::Vec3& origin,
        const RF::Vec3& dirUnit,
        float maxDist,
        RaycastHit& out,
        EID ignoreEid
    ) noexcept
    {
        out = RaycastHit{};

        // IRiftPhysics expects unit direction (your Bullet backend normalizes again, but keep contract tight).
        const float d2 = dirUnit.x * dirUnit.x + dirUnit.y * dirUnit.y + dirUnit.z * dirUnit.z;
        if (d2 <= 1e-12f) return false;

        RiftPhys::RayHit h{};
        const float o3[3] = { origin.x, origin.y, origin.z };
        const float d3[3] = { dirUnit.x, dirUnit.y, dirUnit.z };

        // Current backend signature:
        // bool raycast(const float* o3, const float* d3_unit, float maxT, std::uint32_t ignoreEid, RayHit& out)
        if (!phys.raycast(o3, d3, maxDist, ignoreEid, h)) return false;

        out.hit = true;
        out.eid = (EID)h.eid;
        out.fraction = h.t; // NOTE: in your Bullet impl this is hit fraction (0..1). If you want meters, multiply by maxDist.
        out.point = RF::Vec3{ h.px, h.py, h.pz };
        out.normal = RF::Vec3{ h.nx, h.ny, h.nz };
        return true;
    }

    bool CapsuleSweepClosest(
        RiftPhys::IRiftPhysics& phys,
        const RF::Vec3& from,
        const RF::Vec3& to,
        float radius,
        float height,
        CapsuleSweepHit& out,
        EID ignoreEid
    ) noexcept
    {
        out = CapsuleSweepHit{};

        RiftPhys::SweepHit h{};
        RiftPhys::Pose p0{ from.x, from.y, from.z, 0.0f };
        RiftPhys::Pose p1{ to.x,   to.y,   to.z,   0.0f };

        if (!phys.sweep_capsule(radius, height, p0, p1, ignoreEid, h)) return false;

        out.hit = true;
        out.eid = (EID)h.eid;
        out.fraction = h.t;
        out.startedOverlapping = h.startedOverlapping;
        out.point = RF::Vec3{ h.px, h.py, h.pz };
        out.normal = RF::Vec3{ h.nx, h.ny, h.nz };
        return true;
    }

    void FetchContacts(RiftPhys::IRiftPhysics& phys, std::vector<std::pair<EID, EID>>& out)
    {
        out.clear();

        std::vector<RiftPhys::ContactPair> tmp;
        phys.fetch_contacts(tmp);

        out.reserve(tmp.size());
        for (const auto& c : tmp) {
            if (!c.a || !c.b) continue;
            out.emplace_back((EID)c.a, (EID)c.b);
        }
    }

} // namespace RF::PhysicsBullet
