// ============================================================================
// File: riftphys-bullet/include/api/RiftPhysicsAPI.hpp
// Bullet-backed implementation of the IRiftPhysics contract.
// Canonical: LH + Y-up enforced at compile-time and runtime.
// ============================================================================

#pragma once

#include "include/RiftPhysBullet/api/IRiftPhysics.hpp"

#include <memory>
#include <unordered_map>
#include <vector>
#include <cstdint>

// Bullet only here.
#include <btBulletDynamicsCommon.h>
#include <BulletCollision/CollisionDispatch/btCollisionWorld.h>

namespace RiftPhys {

    class BulletPhysics final : public IRiftPhysics {
    public:
        BulletPhysics() = default;
        ~BulletPhysics() override { shutdown(); }

        void init() override;
        void shutdown() override;

        EID create_static(EID eid, const ShapeDesc&, const Pose&) override;
        EID create_heightfield(EID eid, const HeightfieldInfo&, const Pose&) override;
        EID create_body(EID eid, const RigidBodyDesc&, const Pose&) override;

        void destroy(EID eid) override;

        void step(float dt) override;

        void shift_origin(float dx, float dy, float dz) override;

        void set_velocity(EID eid, float vx, float vy, float vz) override;
        void set_pose_kinematic(EID eid, const Pose&) override;
        bool get_pose(EID eid, Pose& out) const override;

        bool raycast(const float* o3, const float* d3_unit, float maxT,
            EID ignoreEid, RayHit& out) override;

        bool sweep_capsule(float radius, float height,
            const Pose& from, const Pose& to,
            EID ignoreEid,
            SweepHit& out) override;

        void fetch_contacts(std::vector<ContactPair>& out) override;

    private:
        btDefaultCollisionConfiguration* m_cfg = nullptr;
        btCollisionDispatcher* m_disp = nullptr;
        btBroadphaseInterface* m_broad = nullptr;
        btConstraintSolver* m_solver = nullptr;
        btDiscreteDynamicsWorld* m_world = nullptr;

        std::vector<std::unique_ptr<btCollisionShape>> m_shapes;
        std::vector<std::unique_ptr<btMotionState>>    m_motionStates;

        std::unordered_map<std::uint32_t, btRigidBody*>       m_bodies;
        std::unordered_map<std::uint32_t, btCollisionObject*> m_statics;

        static constexpr std::uint32_t Key(EID eid) noexcept { return eid.v; }
        static constexpr bool Valid(EID eid) noexcept { return eid.valid(); }

        btRigidBody* getBody(EID eid) const;
        btCollisionObject* getStatic(EID eid) const;
        const btCollisionObject* getAnyObj(EID eid) const;

        static btTransform toBtXf(const Pose& p);
        static void fromBtXf(const btTransform& t, Pose& out);

        static void applyMaterial(btCollisionObject* obj, const PhysMaterial& m);
        static void applyMaterial(btRigidBody* body, const PhysMaterial& m);

        void removeBody(EID eid);
        void removeStatic(EID eid);
    };

    std::unique_ptr<IRiftPhysics> MakeBulletPhysics();

} // namespace RiftPhys
