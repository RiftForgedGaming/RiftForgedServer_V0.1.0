#include "include/RiftPhysicsBridge-bullet/PhysicsBridge-bullet.hpp"

// REQUIRED: Bullet SDK Headers for types used in the bridge
#include <btBulletDynamicsCommon.h>
#include <BulletCollision/CollisionShapes/btCapsuleShape.h>

#include <cmath>
#include <cassert>

namespace RF::PhysicsBullet {

    // Helper to resolve EID types
    static inline RF::EntityID EidFromBits_(uint32_t v) {
        RF::EntityID e; e.v = v; return e;
    }

    Phys::Pose ResolveSpawnPose(const PhysicsSpawnDesc& spawn) noexcept {
        // Audit Requirement: Strict trigonometric rotation for Center of Mass (CoM)
        const float s = std::sin(spawn.yaw);
        const float c = std::cos(spawn.yaw);

        const float dx = spawn.centerOffsetLocal.x;
        const float dz = spawn.centerOffsetLocal.z;

        // Apply the audited rotation formula
        float worldOffsetX = (dx * c) - (dz * s);
        float worldOffsetZ = (dx * s) + (dz * c);

        Phys::Pose p;
        p.x = spawn.position.x + worldOffsetX;
        p.y = spawn.position.y + spawn.centerOffsetLocal.y; // Y-up (no rotation required)
        p.z = spawn.position.z + worldOffsetZ;
        p.yaw = spawn.yaw;

        return p;
    }

    bool CreateBoxBody(Phys::IRiftPhysics& phys, EID eid, const PhysicsSpawnDesc& spawn,
        const RF::Vec3& halfExtents, float mass) noexcept {
        Phys::EID auditedEid = { static_cast<uint32_t>(eid.v) };
        Phys::Pose centerPose = ResolveSpawnPose(spawn);

        // Call audited core (Assumes Phase::Build is active)
        phys.create_dynamic(auditedEid, centerPose, mass);
        return true;
    }

    void DestroyEntity(Phys::IRiftPhysics& phys, EID eid) noexcept {
        phys.destroy({ static_cast<uint32_t>(eid.v) });
    }

    void FetchNormalizedContacts(Phys::IRiftPhysics& phys, std::vector<Phys::ContactEvent>& out) noexcept {
        phys.consume_contacts(out);
    }

    void SetLinearVelocity(Phys::IRiftPhysics& phys, EID eid, const RF::Vec3& v) noexcept {
        phys.set_linear_velocity({ static_cast<uint32_t>(eid.v) }, { v.x, v.y, v.z });
    }
    void GetLinearVelocity(Phys::IRiftPhysics& phys, EID eid, RF::Vec3& outV) noexcept {
        // 1. Call the interface which returns the 'Velocity' struct
        // We must use the specific EID type the interface expects
        RF::Physics::Velocity coreVel = phys.get_linear_velocity({ static_cast<uint32_t>(eid.v) });

        // 2. Deterministically map the fields to the output Vec3
        // This resolves the C2440 conversion error
        outV.x = coreVel.vx;
        outV.y = coreVel.vy;
        outV.z = coreVel.vz;
    }
    inline Pose ToAuditedPose(const RF::Vec3& pos, float yaw) noexcept {
        Pose p{};
        p.x = pos.x; p.y = pos.y; p.z = pos.z; p.yaw = yaw;
        return p;
    }

    inline RF::Transform FromAuditedPose(const Pose& p) noexcept {
        const float half = p.yaw * 0.5f;
        const RF::Quaternion q{ 0.0f, std::sin(half), 0.0f, std::cos(half) };
        const RF::Vec3 t{ p.x, p.y, p.z };
        return RF::Transform{ t, q };
    }

    bool CreateStaticHeightfield(Phys::IRiftPhysics& phys, EID eid,
        const Phys::HeightfieldInfo& hf, const RF::Vec3& centerP, Phys::MaterialId material) noexcept {
        phys.create_heightfield(eid, hf, centerP, material);
        return true;
    }

    void Step(Phys::IRiftPhysics& phys, float dt) noexcept {
        phys.begin_build();
        phys.end_build();
        phys.step_fixed();
        phys.begin_query();
        phys.end_query();
    }

    void ShiftOrigin(Phys::IRiftPhysics& phys, float dx, float dy, float dz) noexcept {
        phys.rebase_world({ dx, dy, dz });
    }

    // [FIX] Added mask parameter
    bool RaycastClosest(Phys::IRiftPhysics& phys, const RF::Vec3& origin, const RF::Vec3& dirUnit,
        float maxDist, RaycastHit& out, EID ignore, uint32_t mask) noexcept {

        Phys::RaycastHit coreHit;
        // Interface handles "ignore" via internal filtering logic if implemented
        // [FIX] Pass mask to phys.raycast
        if (phys.raycast(origin.x, origin.y, origin.z, dirUnit.x, dirUnit.y, dirUnit.z, maxDist, coreHit, ignore, mask)) {
            out.hit = true;
            out.eid = EidFromBits_(coreHit.hit.v);
            out.fraction = coreHit.t;
            out.point = { coreHit.hx, coreHit.hy, coreHit.hz };
            out.normal = { coreHit.nx, coreHit.ny, coreHit.nz };
            return true;
        }
        return false;
    }

    bool CreateCapsuleBody(
        Phys::IRiftPhysics& phys,
        EID eid,
        const PhysicsSpawnDesc& spawn,
        float radius,
        float height,
        float mass,
        Phys::MaterialId material
    ) noexcept {
        Phys::Pose pose = ResolveSpawnPose(spawn);
        // Note: create_dynamic should be updated in the backend to handle shape descriptors
        phys.create_dynamic({ static_cast<uint32_t>(eid.v) }, pose, mass);
        return true;
    }

    bool GetPose(Phys::IRiftPhysics& phys, EID eid, Phys::Pose& out) noexcept {
        std::vector<Phys::SyncState> states = phys.sync_to_state();
        for (const auto& s : states) {
            if (s.eid.v == eid.v) {
                out = s.pose;
                return true;
            }
        }
        return false;
    }

    // [FIX] Added mask parameter
    bool CapsuleSweep(
        Phys::IRiftPhysics& phys,
        const RF::Vec3& originP,
        const RF::Vec3& dirUnit,
        float maxDist,
        float radius,
        float halfHeight,
        RaycastHit& out,
        EID ignore,
        uint32_t mask
    ) noexcept {
        // 1. Calculate Target Point
        const RF::Vec3 targetP = originP + (dirUnit * maxDist);

        // 2. Map bridge hit to core hit structure
        // Logic: We must bridge the two 'RaycastHit' types because they live in 
        // different namespaces/projects to keep the Bridge decoupled from the Core.
        Phys::RaycastHit coreHit{};

        // [FIX] Pass mask to phys.capsule_cast
        if (phys.capsule_cast(originP, targetP, radius, halfHeight, ignore, coreHit, mask)) {
            out.hit = true;
            out.eid = EidFromBits_(coreHit.hit.v);
            out.fraction = coreHit.t;
            out.point = { coreHit.hx, coreHit.hy, coreHit.hz };
            out.normal = { coreHit.nx, coreHit.ny, coreHit.nz };
            return true;
        }

        return false;
    }
    void SetPoseKinematic(Phys::IRiftPhysics& phys, EID eid, const Pose& pose) noexcept {
        // 1. Retrieve the internal Bullet body pointer via the API
        void* raw_ptr = phys.get_raw_body(eid.v);
        if (!raw_ptr) return;

        btRigidBody* body = static_cast<btRigidBody*>(raw_ptr);

        // 2. Build the Bullet transform from our Pose
        btTransform xform;
        xform.setOrigin(btVector3(pose.x, pose.y, pose.z));

        btQuaternion q;
        q.setRotation(btVector3(0, 1, 0), pose.yaw);
        xform.setRotation(q);

        // 3. Update both the Simulation transform and the MotionState
        // Kinematic bodies require MotionState updates to properly update 
        // the broadphase and trigger collisions at the NEW location.
        body->setWorldTransform(xform);
        if (body->getMotionState()) {
            body->getMotionState()->setWorldTransform(xform);
        }

        // 4. Force-clear velocities to prevent the solver from applying 
        // "pseudo-velocity" based on the teleport distance.
        body->setLinearVelocity(btVector3(0, 0, 0));
        body->setAngularVelocity(btVector3(0, 0, 0));

        // 5. Activate the body (Kinematic bodies can go to sleep)
        body->activate(true);
    }


} // namespace RF::PhysicsBullet