// File: RiftPhysicsBridge-bullet/include/RiftPhysicsBridge-bullet/PhysicsBridge-bullet.hpp

#pragma once

#include <cstdint>
#include <vector>

#include "include/RiftPhysBullet/api/IRiftPhysics.hpp"          // RiftPhys::IRiftPhysics + descriptors
#include "include/RiftShared/Math.hpp"               // RF::Vec3, RF::Transform (yaw-only), RF::Quaternion if you need it
#include "include/RiftShared/Physics/RiftMaterials.hpp"         // MaterialId/MaterialDesc/MaterialTable (optional)

namespace RF::PhysicsBullet {
    using RF::Physics::MaterialId;
    using RF::Physics::MaterialDesc;
    using RF::Physics::MaterialTable;
}

namespace RF::PhysicsBullet {

    using EID = std::uint32_t;

    // Canonical: yaw-only physics pose
    using Pose = RiftPhys::Pose;

    // Gameplay-facing hits (EID instead of BodyId)
    struct RaycastHit {
        bool     hit{ false };
        EID      eid{ 0 };
        float    fraction{ 1.0f };
        RF::Vec3 point{};
        RF::Vec3 normal{};
    };

    struct CapsuleSweepHit {
        bool     hit{ false };
        EID      eid{ 0 };
        float    fraction{ 1.0f };
        bool     startedOverlapping{ false };
        RF::Vec3 point{};
        RF::Vec3 normal{};
    };

    struct ArrowProjectile {
        bool    hit{ false };
        EID     eid{ 0 };
        float   fraction{ 1.0f };
        RF::Vec3 point{};
        RF::Vec3 normal{};
    };

    // Optional spawn contract (kept because it prevents “feet vs center” bugs)
    // For Bullet yaw-only backend, centerOffsetLocal is applied in yaw-space only.
    struct PhysicsSpawnDesc {
        RF::Vec3 position;          // pivot position (world)
        float    yaw{ 0.0f };        // yaw around Z
        RF::Vec3 centerOffsetLocal;  // pivot -> collider center (LOCAL)
    };

    // ---------------- Conversions ----------------
    Pose ToBulletPoseYawOnly(const RF::Transform& t) noexcept;
    RF::Transform FromBulletPoseYawOnly(const Pose& p) noexcept;

    // If you want to keep using your full Pose struct in gameplay-land:
    // This is deliberately lossy (quat->yaw).
    float QuaternionToYaw_Lossy(const RF::Quaternion& q) noexcept;

    // ---------------- Pivot helpers (yaw-only) ----------------
    RF::Vec3 RotateZ(const RF::Vec3& v, float yaw) noexcept;

    Pose PivotToCenterYawOnly(const PhysicsSpawnDesc& spawn) noexcept;

    // ---------------- Creation helpers (EID-indexed) ----------------
    // These wrap IRiftPhysics and enforce a single “how we spawn shapes” contract.

    bool CreateStaticHeightfield(
        RiftPhys::IRiftPhysics& phys,
        EID eid,
        const RiftPhys::HeightfieldInfo& hf,
        const RF::Vec3& originOrTileSpace, // you decide how you want to place tiles (see note below)
        RiftPhys::PhysMaterial mat = {}
    ) noexcept;

    bool CreateCapsuleBody(
        RiftPhys::IRiftPhysics& phys,
        EID eid,
        const PhysicsSpawnDesc& spawn,
        float radius,
        float height,        // cylinder height (Bullet convention)
        float mass,
        MaterialId matId,
        bool dynamic,
        bool kinematic,
        bool ccd
    ) noexcept;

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
    ) noexcept;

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
    ) noexcept;

    void DestroyEntity(RiftPhys::IRiftPhysics& phys, EID eid) noexcept;

    // ---------------- State access ----------------
    bool GetPose(RiftPhys::IRiftPhysics& phys, EID eid, Pose& out) noexcept;
    void SetPoseKinematic(RiftPhys::IRiftPhysics& phys, EID eid, const Pose& p) noexcept;
    void SetVelocity(RiftPhys::IRiftPhysics& phys, EID eid, const RF::Vec3& v) noexcept;

    // ---------------- Queries ----------------
    bool RaycastClosest(
        RiftPhys::IRiftPhysics& phys,
        const RF::Vec3& origin,
        const RF::Vec3& dirUnit,
        float maxDist,
        RaycastHit& out,
        EID ignoreEid = 0
    ) noexcept;

    bool CapsuleSweepClosest(
        RiftPhys::IRiftPhysics& phys,
        const RF::Vec3& from,
        const RF::Vec3& to,
        float radius,
        float height,
        CapsuleSweepHit& out,
        EID ignoreEid = 0
    ) noexcept;

    // Contacts: returns unique EID pairs (unordered)
    void FetchContacts(
        RiftPhys::IRiftPhysics& phys,
        std::vector<std::pair<EID, EID>>& out
    );

} // namespace RF::PhysicsBullet
