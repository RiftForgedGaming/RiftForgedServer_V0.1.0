// RiftPhysicsAPI.hpp
#pragma once

#include "IRiftPhysics.hpp"
#include "BulletCollision/CollisionShapes/btHeightfieldTerrainShape.h"
#include <btBulletDynamicsCommon.h>
#include <unordered_map>
#include <memory>

namespace RF::Physics {
    using EID = RF::EntityID;

    struct PhysicsActor {
        EID eid;
        std::unique_ptr<btRigidBody> body;
        std::unique_ptr<btCollisionShape> shape;
        std::unique_ptr<btMotionState> motion;
        Velocity pendingVelocity{};
        bool hasVelocityIntent{ false };

        explicit PhysicsActor(EID id) : eid{ id } {}
    };

    class BulletPhysics final : public IRiftPhysics {
    public:
        BulletPhysics();
        ~BulletPhysics() override;
        void create_heightfield(EID eid, const HeightfieldInfo& info, const RF::Vec3& centerW, MaterialId material) override;
        void rebase_world(const RF::Vec3& delta) override;
        void begin_build() override;
        void end_build() override;
        void step_fixed() override;
        void begin_query() override;
        void end_query() override;
        std::vector<SyncState> sync_to_state() override;
        void create_dynamic(EID eid, const Pose& pose, float mass) override;
        void destroy(EID eid) override;
        void set_linear_velocity(EID eid, const Velocity& v) override;

        // [FIX] Updated signature to match IRiftPhysics (added mask)
        bool raycast(
            float ox, float oy, float oz,
            float dx, float dy, float dz,
            float maxDist,
            RaycastHit& outHit,
            EID ignore = RF::kInvalidEID,
            uint32_t mask = 0xFFFFFFFF
        ) override;

        Velocity get_linear_velocity(EID eid) override;
        bool raycast_ignored(float ox, float oy, float oz, float dx, float dy, float dz, float maxDist, RaycastHit& outHit, EID ignore);
        void consume_contacts(std::vector<ContactEvent>& out) override;

        // [FIX] Updated signature to match IRiftPhysics (added mask)
        bool capsule_cast(
            const RF::Vec3& from,
            const RF::Vec3& to,
            float radius,
            float halfHeight,
            EID ignore,
            RaycastHit& outHit,
            uint32_t mask = 0xFFFFFFFF
        ) override;

        void* get_raw_body(uint32_t eid_v) override;
        void teleport_actor(EID eid, const Vec3& pos);
    private:
        static constexpr float FIXED_DT = 1.0f / 60.0f;
        static constexpr float EPSILON = 1e-6f;
        static constexpr float MAX_RAY_DIST = 10000.0f;
        Phase m_phase{ Phase::Sync };
        std::unordered_map<uint32_t, std::unique_ptr<PhysicsActor>> m_actors;

        std::unique_ptr<btDefaultCollisionConfiguration>     m_cfg;
        std::unique_ptr<btCollisionDispatcher>               m_disp;
        std::unique_ptr<btBroadphaseInterface>               m_broad;
        std::unique_ptr<btSequentialImpulseConstraintSolver> m_solver;
        std::unique_ptr<btDiscreteDynamicsWorld>             m_world;

        std::vector<ContactEvent> m_contacts;

        static float yaw_from_basis(const btMatrix3x3& b) noexcept;
        void collect_contacts();
    };

} // namespace RF::Physics