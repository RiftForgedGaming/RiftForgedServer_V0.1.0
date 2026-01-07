#pragma once

#include <cstdint>
#include <vector>
#include <utility>

#include "include/RiftPhysBullet/api/IRiftPhysics.hpp"
#include "include/RiftShared/Math.hpp"
#include "include/RiftShared/Physics/RiftMaterials.hpp"
#include "include/RiftShared/Ids.hpp"
#include "include/RiftShared/Physics/PhysicsIds.hpp"
#include "include/RiftShared/Physics/WorldCoords.hpp"

namespace RF::PhysicsBullet {

    namespace Phys = RF::Physics;

    using EID = RF::EntityID;
    using Pose = Phys::Pose;

    // ---------------- Canon guards ----------------
    namespace detail {
        namespace WC = RF::Shared::Physics::WorldCoords;
        static_assert(WC::kHandedness == WC::Handedness::Left, "Bridge requires LH canonical world.");
        static_assert(WC::kUpAxisIndex == 1, "Bridge requires Y-up canonical world.");
    }

    struct RaycastHit {
        bool     hit{ false };
        EID      eid{ RF::kInvalidEID };
        float    fraction{ 1.0f };
        RF::Vec3 point{};
        RF::Vec3 normal{};
    };

    struct PhysicsSpawnDesc {
        RF::Vec3 position;
        float    yaw{ 0.0f };
        RF::Vec3 centerOffsetLocal;
    };

    // ---------------- Conversions ----------------
    Pose ToAuditedPose(const RF::Vec3& pos, float yaw) noexcept;
    RF::Transform FromAuditedPose(const Pose& p) noexcept;
    Pose ResolveSpawnPose(const PhysicsSpawnDesc& spawn) noexcept;

    // ---------------- Creation ----------------

    bool CreateBoxBody(
        Phys::IRiftPhysics& phys,
        EID eid,
        const PhysicsSpawnDesc& spawn,
        const RF::Vec3& halfExtents,
        float mass
    ) noexcept;

    /**
     * @brief Bridges RiftWorld to the Heightfield creator in IRiftPhysics
     */
    bool CreateStaticHeightfield(
        Phys::IRiftPhysics& phys,
        EID eid,
        const Phys::HeightfieldInfo& hf,
        const RF::Vec3& centerP,
        Phys::MaterialId material = Phys::MaterialId::Terrain
    ) noexcept;

    void DestroyEntity(Phys::IRiftPhysics& phys, EID eid) noexcept;

    // ---------------- Simulation & World Control ----------------

    void Step(Phys::IRiftPhysics& phys, float dt) noexcept;

    /**
     * @brief Maps to audited rebase_world for precision management
     */
    void ShiftOrigin(Phys::IRiftPhysics& phys, float dx, float dy, float dz) noexcept;

    void SetLinearVelocity(Phys::IRiftPhysics& phys, EID eid, const RF::Vec3& v) noexcept;
    void GetLinearVelocity(Phys::IRiftPhysics& phys, EID eid, RF::Vec3& outV) noexcept;

    // [FIX] Added mask parameter
    bool RaycastClosest(
        Phys::IRiftPhysics& phys,
        const RF::Vec3& origin,
        const RF::Vec3& dirUnit,
        float maxDist,
        RaycastHit& out,
        EID ignore = RF::kInvalidEID,
        uint32_t mask = 0xFFFFFFFF
    ) noexcept;

    bool CreateCapsuleBody(
        Phys::IRiftPhysics& phys,
        EID eid,
        const PhysicsSpawnDesc& spawn,
        float radius,
        float height,
        float mass,
        Phys::MaterialId material = Phys::MaterialId::Default
    ) noexcept;

    bool GetPose(Phys::IRiftPhysics& phys, EID eid, Phys::Pose& out) noexcept;

    // [FIX] Added mask parameter
    bool CapsuleSweep(
        Phys::IRiftPhysics& phys,
        const RF::Vec3& originP,
        const RF::Vec3& dirUnit,
        float maxDist,
        float radius,
        float halfHeight,
        RaycastHit& out,
        EID ignore = RF::kInvalidEID,
        uint32_t mask = 0xFFFFFFFF
    ) noexcept;

    void SetPoseKinematic(Phys::IRiftPhysics& phys, EID eid, const Pose& pose) noexcept;

} // namespace RF::PhysicsBullet