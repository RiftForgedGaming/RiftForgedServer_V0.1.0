// File: RiftTypes/include/Shared/Physics/PhysicsBridge.hpp

#pragma once

#include <cstdint>

#include "include/RiftShared/Physics/PhysicsWorld.hpp"        // RiftPhysRust::World, RPhys* types
#include "include/RiftShared/Math.hpp"             // RF::Vec3, RF::Quaternion, RF::Transform
#include "include/RiftShared/Physics/RiftMaterials.hpp"       // MaterialId, MaterialDesc, MaterialTable (optional convenience)

namespace RF::Physics {

    using PhysWorld = RiftPhysRust::World;
    using BodyId = std::uint32_t;

    inline constexpr BodyId kInvalidBodyId = RPHYS_INVALID_BODY_ID;

    // Physics-authoritative pose (full 3D).
    struct Pose {
        RF::Vec3       position;  // NOTE: This is whatever space you decide (pivot or CoM). Keep it explicit at call sites.
        RF::Quaternion rotation;  // full quaternion
    };

    struct Velocity {
        RF::Vec3 linear;
        RF::Vec3 angular;
    };

    // Explicit spawn contract: avoids the "feet vs center" bug.
    // position = entity pivot in world space (e.g., "feet pivot" or "visual pivot")
    // centerOffsetLocal = local-space offset from pivot -> physics CoM (or collider center) used by RPhys
    struct PhysicsSpawnDesc {
        RF::Vec3       position;         // pivot position (world)
        RF::Quaternion rotation;         // full rotation
        RF::Vec3       centerOffsetLocal; // pivot -> CoM in LOCAL space
    };

    struct RaycastHit {
        bool     hit{ false };
        BodyId   body{ 0 };
        float    fraction{ 1.0f };
        RF::Vec3 point{};
        RF::Vec3 normal{};
    };

    struct CapsuleSweepHit {
        bool     hit{ false };
        BodyId   body{ 0 };
        float    fraction{ 1.0f };
        bool     startedOverlapping{ false };
        RF::Vec3 point{};
        RF::Vec3 normal{};
    };

    // --- conversions between RF math and RPhys types ---

    RPhysVec3        ToRPhysVec3(const RF::Vec3& v) noexcept;
    RF::Vec3         FromRPhysVec3(const RPhysVec3& v) noexcept;

    RPhysQuat        ToRPhysQuat(const RF::Quaternion& q) noexcept;
    RF::Quaternion   FromRPhysQuat(const RPhysQuat& q) noexcept;

    RPhysIsometry    ToRPhysIso(const Pose& p) noexcept;
    Pose             FromRPhysIso(const RPhysIsometry& iso) noexcept;

    // These are LOSY. Keep them for legacy, but make the loss explicit.
    [[deprecated("Yaw-only; use GetPose/SetPose with Pose.")]]
    RPhysIsometry    ToRPhysIsoYawOnly(const RF::Transform& t) noexcept;

    [[deprecated("Yaw-only; use GetPose/SetPose with Pose.")]]
    RF::Transform    FromRPhysIsoYawOnly(const RPhysIsometry& iso) noexcept;

    RPhysVelocity    ToRPhysVelocity(const Velocity& v) noexcept;
    Velocity         FromRPhysVelocity(const RPhysVelocity& v) noexcept;

    RPhysMaterial    ToRPhysMaterial(const MaterialDesc& d) noexcept;

    // Convenience only (couples to MaterialTable singleton).
    RPhysMaterial    ToRPhysMaterial(MaterialId id) noexcept;

    // --- pivot/CoM helpers ---
    // pivot -> CoM (local offset) applied using full rotation.
    Pose PivotToCom(const Pose& pivotPose, const RF::Vec3& centerOffsetLocal) noexcept;
    Pose ComToPivot(const Pose& comPose, const RF::Vec3& centerOffsetLocal) noexcept;

    // --- body creation helpers ---
    // Returns RPhysResult. On success, outBodyId is valid (non-zero / non-kInvalidBodyId).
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
    ) noexcept;

    RPhysResult AddBoxBody(
        PhysWorld& world,
        const PhysicsSpawnDesc& spawn,
        const RF::Vec3& halfExtents,
        float                    mass,
        const MaterialDesc& mat,
        bool                     dynamic,
        std::uint32_t            userTag,
        BodyId& outBodyId
    ) noexcept;

    RPhysResult AddSphereBody(
        PhysWorld& world,
        const PhysicsSpawnDesc& spawn,
        float                    radius,
        float                    mass,
        const MaterialDesc& mat,
        bool                     dynamic,
        std::uint32_t            userTag,
        BodyId& outBodyId
    ) noexcept;

    // Convenience overloads (MaterialId -> MaterialDesc).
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
    ) noexcept;

    RPhysResult AddBoxBody(
        PhysWorld& world,
        const PhysicsSpawnDesc& spawn,
        const RF::Vec3& halfExtents,
        float                    mass,
        MaterialId               matId,
        bool                     dynamic,
        std::uint32_t            userTag,
        BodyId& outBodyId
    ) noexcept;

    RPhysResult AddSphereBody(
        PhysWorld& world,
        const PhysicsSpawnDesc& spawn,
        float                    radius,
        float                    mass,
        MaterialId               matId,
        bool                     dynamic,
        std::uint32_t            userTag,
        BodyId& outBodyId
    ) noexcept;

    RPhysResult RemoveBody(PhysWorld& world, BodyId body) noexcept;

    // --- state access (physics-authoritative) ---
    [[deprecated("CoM-space. Gameplay should use GetPosePivot/SetPosePivot.")]]
    RPhysResult GetPoseCom(const PhysWorld& world, BodyId body, Pose& outPose) noexcept;
    
    [[deprecated("CoM-space. Gameplay should use GetPosePivot/SetPosePivot.")]]
    RPhysResult SetPoseCom(PhysWorld& world, BodyId body, const Pose& pose) noexcept;

    // Legacy yaw-only access (explicitly lossy).
    [[deprecated("Yaw-only; use Pose overloads.")]]
    RPhysResult GetPoseYawOnly(const PhysWorld& world, BodyId body, RF::Transform& out) noexcept;

    [[deprecated("Yaw-only; use Pose overloads.")]]
    RPhysResult SetPoseYawOnly(PhysWorld& world, BodyId body, const RF::Transform& t) noexcept;

    RPhysResult GetVelocity(const PhysWorld& world, BodyId body, Velocity& out) noexcept;
    RPhysResult SetVelocity(PhysWorld& world, BodyId body, const Velocity& vel) noexcept;

    // No swallowing. Callers decide whether failure is "cancel ability" or "fatal".
    RPhysResult ApplyImpulse(PhysWorld& world, BodyId body, const RF::Vec3& impulse) noexcept;

    // --- queries ---
    // Return RPhysResult. On RPHYS_OK, outHit.hit distinguishes hit vs miss.
    RPhysResult RaycastClosest(
        const PhysWorld& world,   // <-- const
        const RF::Vec3& origin,
        const RF::Vec3& dirUnit,
        float maxDist,
        RaycastHit& outHit,
        BodyId ignoreBody = 0
    ) noexcept;

    RPhysResult CapsuleSweepClosest(
        const PhysWorld& world,   // <-- const
        const RF::Vec3& from,
        const RF::Vec3& to,
        float radius,
        float halfHeight,
        CapsuleSweepHit& outHit,
        BodyId ignoreBody = 0
    ) noexcept;

    // Pivot-space pose access (gameplay-facing).
    // centerOffsetLocal = pivot -> CoM in LOCAL space (same value you used at spawn)
    RPhysResult GetPosePivot(
        const PhysWorld& world,
        BodyId body,
        const RF::Vec3& centerOffsetLocal,
        Pose& outPivotPose
    ) noexcept;

    RPhysResult SetPosePivot(
        PhysWorld& world,
        BodyId body,
        const RF::Vec3& centerOffsetLocal,
        const Pose& pivotPose
    ) noexcept;

} // namespace RF::Physics
