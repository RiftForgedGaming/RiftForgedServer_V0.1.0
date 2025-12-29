// ============================================================================
// File: RiftPhysicsBridge-bullet/src/RiftPhysicsBridge-bullet/PhysicsBridge-bullet.cpp
// Canonical: Left-Handed (LH) + Y-up
//   - Ground plane: X/Z
//   - Yaw: radians about +Y
//   - +yaw rotates +X toward +Z (LH)
// ============================================================================

#include "include/RiftPhysicsBridge-bullet/PhysicsBridge-bullet.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

using RF::Physics::MaterialId;
using RF::Physics::MaterialDesc;
using RF::Physics::MaterialTable;

namespace RF::PhysicsBullet {

    // ---------------- Backend EID <-> Frontend EID ----------------
    static inline RiftPhys::EID ToPhysId(EID eid) noexcept {
        RiftPhys::EID out{};
        out.v = eid.v;
        return out;
    }

    static inline EID FromPhysId(RiftPhys::EID id) noexcept {
        return EID{ id.v };
    }

    static inline bool PhysValid(RiftPhys::EID id) noexcept {
        return id.valid();
    }

    // ---------------- Pose conversions ----------------
    Pose ToBulletPoseYawOnly(const RF::Transform& t) noexcept {
        // Assumes RF::Transform is already canonical (LH + Y-up, yaw about +Y).
        return Pose{ t.px, t.py, t.pz, t.yaw };
    }

    RF::Transform FromBulletPoseYawOnly(const Pose& p) noexcept {
        RF::Transform t{};
        t.px = p.px; t.py = p.py; t.pz = p.pz;
        t.yaw = p.yaw;
        return t;
    }

    // ---------------- Quaternion -> yaw (lossy, Y-up) ----------------
    //
    // Extracts yaw about +Y (canonical LH).
    // For a rotation about Y only, matrix first column is:
    //   [ cos(yaw) ]
    //   [   0      ]
    //   [ sin(yaw) ]   (LH)
    //
    // We compute that from quaternion -> basis vectors:
    // forward(+Z) / right(+X) etc; using the standard quaternion->matrix terms.
    float QuaternionToYaw_Lossy(const RF::Quaternion& q) noexcept {
        // Standard quaternion terms.
        const float xx = q.x * q.x;
        const float yy = q.y * q.y;
        const float zz = q.z * q.z;

        const float xy = q.x * q.y;
        const float xz = q.x * q.z;
        const float yz = q.y * q.z;

        const float wx = q.w * q.x;
        const float wy = q.w * q.y;
        const float wz = q.w * q.z;

        // Column 0 (local +X in world) from quaternion->matrix:
        // m00 = 1 - 2(yy+zz)
        // m10 = 2(xy + wz)
        // m20 = 2(xz - wy)
        const float m00 = 1.0f - 2.0f * (yy + zz);
        const float m20 = 2.0f * (xz - wy);

        // Canonical LH yaw about Y uses local +X projected onto XZ:
        // yaw = atan2(m20, m00)
        return std::atan2(m20, m00);
    }

    // ---------------- Rotate around Y (XZ plane) ----------------
    //
    // Canonical LH yaw: +yaw rotates +X toward +Z.
    // Rotation about Y:
    //   x' =  c*x - s*z
    //   z' =  s*x + c*z
    //   y' =  y
    RF::Vec3 RotateY(const RF::Vec3& v, float yaw) noexcept {
        const float c = std::cos(yaw);
        const float s = std::sin(yaw);
        return RF::Vec3{ c * v.x - s * v.z, v.y, s * v.x + c * v.z };
    }

    Pose PivotToCenterYawOnly(const PhysicsSpawnDesc& spawn) noexcept {
        const RF::Vec3 offsW = RotateY(spawn.centerOffsetLocal, spawn.yaw);

        Pose p{};
        p.px = spawn.position.x + offsW.x;
        p.py = spawn.position.y + offsW.y;
        p.pz = spawn.position.z + offsW.z;
        p.yaw = spawn.yaw;
        return p;
    }

    static RiftPhys::PhysMaterial MatFromId(MaterialId id) noexcept {
        const MaterialDesc& d = MaterialTable::Instance().Get(id);
        RiftPhys::PhysMaterial m{};
        m.friction = d.mu_dynamic;
        m.restitution = d.restitution;
        return m;
    }

    // ---------------- Creation helpers ----------------
    bool CreateStaticHeightfield(
        RiftPhys::IRiftPhysics& phys,
        EID eid,
        const RiftPhys::HeightfieldInfo& hf,
        const RF::Vec3& originOrTileSpace,
        RiftPhys::PhysMaterial mat
    ) noexcept {
        if (!eid.valid()) return false;

        // Hard reject if someone tries to pass non-Y-up heightfields through this bridge.
        // Canon: upAxis MUST be 1 (Y).
        if (hf.upAxis != 1) return false;

        RiftPhys::HeightfieldInfo local = hf;

        // Optional override if caller supplied a non-default material.
        if (mat.friction != 0.0f || mat.restitution != 0.0f) {
            local.mat = mat;
        }

        RiftPhys::Pose p{};
        p.px = originOrTileSpace.x;
        p.py = originOrTileSpace.y;
        p.pz = originOrTileSpace.z;
        p.yaw = 0.0f;

        const RiftPhys::EID created = phys.create_heightfield(ToPhysId(eid), local, p);
        return PhysValid(created);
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
    ) noexcept {
        if (!eid.valid()) return false;

        RiftPhys::RigidBodyDesc rb{};
        rb.dynamic = dynamic;
        rb.mass = mass;
        rb.kinematic = kinematic;
        rb.ccd = ccd;

        rb.shape.kind = RiftPhys::ShapeKind::Capsule;
        rb.shape.x = radius;
        rb.shape.y = height; // cylinder height (excludes hemispheres), Y-aligned
        rb.shape.mat = MatFromId(matId);

        const Pose center = PivotToCenterYawOnly(spawn);
        const RiftPhys::EID created = phys.create_body(ToPhysId(eid), rb, center);
        return PhysValid(created);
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
    ) noexcept {
        if (!eid.valid()) return false;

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
        const RiftPhys::EID created = phys.create_body(ToPhysId(eid), rb, center);
        return PhysValid(created);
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
    ) noexcept {
        if (!eid.valid()) return false;

        RiftPhys::RigidBodyDesc rb{};
        rb.dynamic = dynamic;
        rb.mass = mass;
        rb.kinematic = kinematic;
        rb.ccd = ccd;

        rb.shape.kind = RiftPhys::ShapeKind::Sphere;
        rb.shape.x = radius;
        rb.shape.mat = MatFromId(matId);

        const Pose center = PivotToCenterYawOnly(spawn);
        const RiftPhys::EID created = phys.create_body(ToPhysId(eid), rb, center);
        return PhysValid(created);
    }

    void DestroyEntity(RiftPhys::IRiftPhysics& phys, EID eid) noexcept {
        if (eid.valid()) phys.destroy(ToPhysId(eid));
    }

    // ---------------- Simulation control ----------------
    void Step(RiftPhys::IRiftPhysics& phys, float dt) noexcept {
        phys.step(dt);
    }

    void ShiftOrigin(RiftPhys::IRiftPhysics& phys, float dx, float dy, float dz) noexcept {
        phys.shift_origin(dx, dy, dz);
    }

    // ---------------- State access ----------------
    bool GetPose(RiftPhys::IRiftPhysics& phys, EID eid, Pose& out) noexcept {
        if (!eid.valid()) { out = Pose{}; return false; }
        return phys.get_pose(ToPhysId(eid), out);
    }

    void SetPoseKinematic(RiftPhys::IRiftPhysics& phys, EID eid, const Pose& p) noexcept {
        if (eid.valid()) phys.set_pose_kinematic(ToPhysId(eid), p);
    }

    void SetVelocity(RiftPhys::IRiftPhysics& phys, EID eid, const RF::Vec3& v) noexcept {
        if (eid.valid()) phys.set_velocity(ToPhysId(eid), v.x, v.y, v.z);
    }

    // ---------------- Queries ----------------
    bool RaycastClosest(
        RiftPhys::IRiftPhysics& phys,
        const RF::Vec3& origin,
        const RF::Vec3& dirUnit,
        float maxDist,
        RaycastHit& out,
        EID ignoreEid
    ) noexcept {
        out = RaycastHit{};

        const float d2 = dirUnit.x * dirUnit.x + dirUnit.y * dirUnit.y + dirUnit.z * dirUnit.z;
        if (d2 <= 1e-12f) return false;

        RiftPhys::RayHit h{};
        const float o3[3] = { origin.x, origin.y, origin.z };
        const float d3[3] = { dirUnit.x, dirUnit.y, dirUnit.z };

        if (!phys.raycast(o3, d3, maxDist, ToPhysId(ignoreEid), h)) return false;

        out.hit = true;
        out.eid = FromPhysId(h.eid);
        out.fraction = h.t;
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
    ) noexcept {
        out = CapsuleSweepHit{};

        RiftPhys::SweepHit h{};
        // Sweep is translational only here; yaw=0 by design for "movement capsule".
        RiftPhys::Pose p0{ from.x, from.y, from.z, 0.0f };
        RiftPhys::Pose p1{ to.x,   to.y,   to.z,   0.0f };

        if (!phys.sweep_capsule(radius, height, p0, p1, ToPhysId(ignoreEid), h)) return false;

        out.hit = true;
        out.eid = FromPhysId(h.eid);
        out.fraction = h.t;
        out.startedOverlapping = h.startedOverlapping;
        out.point = RF::Vec3{ h.px, h.py, h.pz };
        out.normal = RF::Vec3{ h.nx, h.ny, h.nz };
        return true;
    }

    void FetchContacts(RiftPhys::IRiftPhysics& phys, std::vector<std::pair<EID, EID>>& out) {
        out.clear();

        std::vector<RiftPhys::ContactPair> tmp;
        phys.fetch_contacts(tmp);

        out.reserve(tmp.size());
        for (const auto& c : tmp) {
            const EID a = FromPhysId(c.a);
            const EID b = FromPhysId(c.b);
            if (!a.valid() || !b.valid()) continue;

            EID aa = a;
            EID bb = b;
            if (aa.v > bb.v) std::swap(aa, bb);
            out.emplace_back(aa, bb);
        }

        std::sort(out.begin(), out.end(),
            [](const auto& lhs, const auto& rhs) {
                if (lhs.first.v != rhs.first.v) return lhs.first.v < rhs.first.v;
                return lhs.second.v < rhs.second.v;
            });

        out.erase(std::unique(out.begin(), out.end(),
            [](const auto& lhs, const auto& rhs) {
                return lhs.first == rhs.first && lhs.second == rhs.second;
            }), out.end());
    }

} // namespace RF::PhysicsBullet
