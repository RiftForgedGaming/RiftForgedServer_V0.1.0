// File: RiftTypes/include/RiftShared/Physics/PhysicsBridge.hpp
#pragma once

#include <cstdint>

#include "PhysicsWorld.hpp"                 // RiftPhysRust::World, RPhys* types
#include "../Math.hpp"          // RF::Vec3, RF::Quat, RF::Transform
#include "RiftMaterials.hpp" // your material definitions

namespace RF::Physics {

    using PhysWorld = RiftPhysRust::World;
    using BodyId = std::uint32_t;

    struct Pose {
        RF::Vec3 position;
        RF::Quaternion rotation;
    };

    struct Velocity {
        RF::Vec3 linear;
        RF::Vec3 angular;
    };

    struct RaycastHit {
        bool    hit{ false };
        BodyId  body{ 0 };
        float   fraction{ 1.0f };
        RF::Vec3 point{};
        RF::Vec3 normal{};
    };

    struct CapsuleSweepHit {
        bool    hit{ false };
        BodyId  body{ 0 };
        float   fraction{ 1.0f };
        bool    startedOverlapping{ false };
        RF::Vec3 point{};
        RF::Vec3 normal{};
    };

    // --- conversions between RF math and RPhys types ---

    RPhysVec3   ToRPhysVec3(const RF::Vec3& v);
    RF::Vec3    FromRPhysVec3(const RPhysVec3& v);

    RPhysQuat   ToRPhysQuat(const RF::Quaternion& q);
    RF::Quaternion    FromRPhysQuat(const RPhysQuat& q);

    RPhysIsometry ToRPhysIso(const RF::Transform& t);
    RF::Transform FromRPhysIso(const RPhysIsometry& iso);

    RPhysVelocity ToRPhysVelocity(const Velocity& v);
    Velocity      FromRPhysVelocity(const RPhysVelocity& v);

    RPhysMaterial ToRPhysMaterial(MaterialId id);
    
    // --- body creation helpers (RF types in, FFI types inside) ---

    BodyId AddCapsuleBody(
        PhysWorld& world,
        const RF::Transform& t,
        float           radius,
        float           halfHeight,
        float           mass,
        const RF::Physics::MaterialId& mat,
        bool            dynamic,
        std::uint32_t   userTag
    );

    BodyId AddBoxBody(
        PhysWorld& world,
        const RF::Transform& t,
        const RF::Vec3& halfExtents,
        float           mass,
        const RF::Physics::MaterialId& mat,
        bool            dynamic,
        std::uint32_t   userTag
    );

    BodyId AddSphereBody(
        PhysWorld& world,
        const RF::Transform& t,
        float           radius,
        float           mass,
        const RF::Physics::MaterialId& mat,
        bool            dynamic,
        std::uint32_t   userTag
    );

    bool RemoveBody(PhysWorld& world, BodyId body);

    // --- state access ---

    bool GetPose(PhysWorld& world, BodyId body, RF::Transform& out);
    bool SetPose(PhysWorld& world, BodyId body, const RF::Transform& t);

    bool GetVelocity(PhysWorld& world, BodyId body, Velocity& out);
    bool SetVelocity(PhysWorld& world, BodyId body, const Velocity& vel);

    void ApplyImpulse(PhysWorld& world, BodyId body, const RF::Vec3& impulse);

    // --- queries ---

    bool RaycastClosest(
        PhysWorld& world,
        const RF::Vec3& origin,
        const RF::Vec3& dirUnit,
        float           maxDist,
        RaycastHit& outHit,
        BodyId          ignoreBody = 0
    );

    bool CapsuleSweepClosest(
        PhysWorld& world,
        const RF::Vec3& from,
        const RF::Vec3& to,
        float           radius,
        float           halfHeight,
        CapsuleSweepHit& outHit,
        BodyId          ignoreBody = 0
    );

} // namespace RF::Physics
