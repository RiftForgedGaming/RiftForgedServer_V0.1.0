// ============================================================================
// File: RiftPhysicsBridge-bullet/include/RiftPhysicsBridge-bullet/PhysicsBridge-bullet.hpp
// Bridge helpers for RiftPhys (Bullet backend).
// Canonical: Left-Handed (LH) + Y-up
//   - Up axis: +Y
//   - Ground plane: X/Z
//   - Yaw: radians about +Y
//     yaw=0 aligns local +X with world +X
//     +yaw rotates local +X toward world +Z (LH)
// ============================================================================

#pragma once

#include <cstdint>
#include <vector>
#include <utility>
#include <type_traits>

#include "include/RiftPhysBullet/api/IRiftPhysics.hpp"
#include "include/RiftShared/Math.hpp"
#include "include/RiftShared/Physics/RiftMaterials.hpp"
#include "include/RiftShared/Ids.hpp"
#include "include/RiftShared/Physics/PhysicsIds.hpp"
#include "include/RiftShared/Physics/WorldCoords.hpp"

namespace RF::PhysicsBullet {

    using RF::Physics::MaterialId;
    using RF::Physics::MaterialDesc;
    using RF::Physics::MaterialTable;

    using EID = RF::EntityID;
    using Pose = RiftPhys::Pose; // yaw-only backend pose (canonical)

    // ---------------- Canon guards ----------------
    namespace detail {
        namespace WC = RF::Shared::Physics::WorldCoords;
        static_assert(WC::kHandedness == WC::Handedness::Left, "Bridge requires LH canonical world.");
        static_assert(WC::kUpAxisIndex == 1, "Bridge requires Y-up canonical world (AxisIndex=1).");
    }

    struct RaycastHit {
        bool     hit{ false };
        EID      eid{ RF::kInvalidEID };
        float    fraction{ 1.0f };
        RF::Vec3 point{};
        RF::Vec3 normal{};
    };

    struct CapsuleSweepHit {
        bool     hit{ false };
        EID      eid{ RF::kInvalidEID };
        float    fraction{ 1.0f };
        bool     startedOverlapping{ false };
        RF::Vec3 point{};
        RF::Vec3 normal{};
    };

    struct ArrowProjectile {
        bool     hit{ false };
        EID      eid{ RF::kInvalidEID };
        float    fraction{ 1.0f };
        RF::Vec3 point{};
        RF::Vec3 normal{};
    };

    struct PhysicsSpawnDesc {
        RF::Vec3 position;          // world position (canonical)
        float    yaw{ 0.0f };        // radians about +Y (canonical)
        RF::Vec3 centerOffsetLocal;  // local offset to shape center (rotated by yaw about Y)
    };

    // ---------------- Conversions ----------------
    Pose          ToBulletPoseYawOnly(const RF::Transform& t) noexcept;
    RF::Transform FromBulletPoseYawOnly(const Pose& p) noexcept;

    // Deliberately lossy (quat -> yaw about +Y, canonical LH)
    float QuaternionToYaw_Lossy(const RF::Quaternion& q) noexcept;

    // ---------------- Pivot helpers (yaw-only, Y-up) ----------------
    RF::Vec3 RotateY(const RF::Vec3& v, float yaw) noexcept; // rotates in XZ plane
    Pose     PivotToCenterYawOnly(const PhysicsSpawnDesc& spawn) noexcept;

    // ---------------- Creation helpers (EID-indexed) ----------------
    // Heightfield contract: grid spans world X/Z, height along +Y.
    bool CreateStaticHeightfield(
        RiftPhys::IRiftPhysics& phys,
        EID eid,
        const RiftPhys::HeightfieldInfo& hf,
        const RF::Vec3& originOrTileSpace,
        RiftPhys::PhysMaterial mat = {}
    ) noexcept;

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

    // ---------------- Simulation control (wrappers) ----------------
    void Step(RiftPhys::IRiftPhysics& phys, float dt) noexcept;
    void ShiftOrigin(RiftPhys::IRiftPhysics& phys, float dx, float dy, float dz) noexcept;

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
        EID ignoreEid = RF::kInvalidEID
    ) noexcept;

    bool CapsuleSweepClosest(
        RiftPhys::IRiftPhysics& phys,
        const RF::Vec3& from,
        const RF::Vec3& to,
        float radius,
        float height,
        CapsuleSweepHit& out,
        EID ignoreEid = RF::kInvalidEID
    ) noexcept;

    void FetchContacts(
        RiftPhys::IRiftPhysics& phys,
        std::vector<std::pair<EID, EID>>& out
    );

} // namespace RF::PhysicsBullet
