// File: riftphys-bullet/include/api/RiftPhysicsAPI.hpp
#pragma once
#include "include/RiftPhysBullet/api/IRiftPhysics.hpp"

#include <memory>
#include <unordered_map>
#include <vector>

// Bullet only here.
#include <btBulletDynamicsCommon.h>
#include <BulletCollision/CollisionDispatch/btCollisionWorld.h>

namespace RiftPhys {

    // Bullet-backed implementation of the IRiftPhysics contract.
    class BulletPhysics final : public IRiftPhysics {
    public:
        BulletPhysics() = default;
        ~BulletPhysics() override { shutdown(); }

        void init() override;
        void shutdown() override;

        std::uint32_t create_static(std::uint32_t eid, const ShapeDesc&, const Pose&) override;
        std::uint32_t create_heightfield(std::uint32_t eid, const HeightfieldInfo&, const Pose&) override;
        std::uint32_t create_body(std::uint32_t eid, const RigidBodyDesc&, const Pose&) override;

        void destroy(std::uint32_t eid) override;

        void step(float dt) override;

        void shift_origin(float dx, float dy, float dz) override;

        void set_velocity(std::uint32_t eid, float vx, float vy, float vz) override;
        void set_pose_kinematic(std::uint32_t eid, const Pose&) override;
        bool get_pose(std::uint32_t eid, Pose& out) const override;

        bool raycast(const float* o3, const float* d3_unit, float maxT, std::uint32_t ignoreEid, RayHit& out) override;

        bool sweep_capsule(float radius, float height,
            const Pose& from, const Pose& to,
            std::uint32_t ignoreEid,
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

        // EID -> Bullet object (EID is canonical id, no extra ids)
        std::unordered_map<std::uint32_t, btRigidBody*>       m_bodies;
        std::unordered_map<std::uint32_t, btCollisionObject*> m_statics;

        btRigidBody* getBody(std::uint32_t eid) const;
        btCollisionObject* getStatic(std::uint32_t eid) const;
        const btCollisionObject* getAnyObj(std::uint32_t eid) const;

        static btTransform toBtXf(const Pose& p);
        static void fromBtXf(const btTransform& t, Pose& out);

        static void applyMaterial(btCollisionObject* obj, const PhysMaterial& m);
        static void applyMaterial(btRigidBody* body, const PhysMaterial& m);

        void removeBody(std::uint32_t eid);
        void removeStatic(std::uint32_t eid);
    };

    // Factory entry used by IRiftPhysics.cpp
    std::unique_ptr<IRiftPhysics> MakeBulletPhysics();

} // namespace RiftPhys
