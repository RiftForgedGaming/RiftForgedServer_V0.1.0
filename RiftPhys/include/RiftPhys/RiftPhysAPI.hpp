// ======================== RiftPhysAPI.hpp ========================
#pragma once

// Minimal Bullet wrapper for RiftForged server usage (Z-up world).
// Features:
//  - World init/teardown (single or multi-threaded pipeline)
//  - Add/remove rigid bodies (capsule + static plane/mesh hooks)
//  - Raycasts (filtering, backface culling)
//  - Capsule convex sweeps (self-exclusion, penetration slop)
//  - Simple benchmarking hooks
//  - Ready for MT; GPU/OpenCL path left as optional experiment hook
//
// Notes:
//  - Bullet capsule height = cylindrical section height (excludes the 2 hemispheres).
//  - We use Z-up (btCapsuleShapeZ). If you switch to Y-up, swap to btCapsuleShape.
//  - Collision filtering uses 16-bit groups/masks.
//  - Keep shapes alive for the lifetime of any body referencing them.
//
// Compile options:
//  - Define RIFT_BULLET_MT to use Bullet's *Mt classes (if available in your build).
//  - Define RIFT_BULLET_DEBUG to enable extra asserts/logs.

#include <cstdint>
#include <unordered_map>
#include <vector>
#include <memory>

// Bullet
#include <btBulletDynamicsCommon.h>
#include <BulletCollision/CollisionDispatch/btGhostObject.h>
#include <BulletCollision/CollisionDispatch/btCollisionWorld.h>

//#define RIFT_BULLET_MT
#ifdef RIFT_BULLET_MT
#include <BulletCollision/CollisionDispatch/btCollisionDispatcherMt.h>
#include <BulletDynamics/ConstraintSolver/btConstraintSolver.h>
#include <BulletDynamics/Dynamics/btDiscreteDynamicsWorldMt.h>
#endif

namespace RFPhys {

    // ---------------- Simple math structs (decouple from other modules) ----------------
    struct float3 { float x{ 0 }, y{ 0 }, z{ 0 }; };
    struct quat { float x{ 0 }, y{ 0 }, z{ 0 }, w{ 1 }; };

    // ---------------- Collision filtering ----------------
    using CollBits = uint16_t; // up to 16 distinct groups

    // ---------------- Raycast API ----------------
    struct RaycastQuery {
        float3 origin;          // world-space
        float3 dir;             // need not be normalized; we normalize internally
        float  maxDist{ 1000.f };
        CollBits group{ 0x0001 }; // caller's group
        CollBits mask{ 0xFFFF };  // which groups to hit
        bool   backfaceCulling{ false }; // triangle backface culling
        uint32_t ignoreEntity{ 0 };      // optional: skip this entity id (owner)
    };

    struct RaycastHit {
        bool   hit{ false };
        uint32_t entityId{ 0 };
        float3 point{};
        float3 normal{};
        float  fraction{ 1.f };   // [0,1] along the segment
    };

    // ---------------- PROJECTILE TESTING -----------------
    // struct ProjectileQuery{
    //     float3 origin;
    //     float3 dir;
    // }; 
    //struct GunshotProjectile {
    //    
    //};
    //struct BowProjectile {};
    // struct HandCrossbowProjectile?

    // ---------------- Capsule sweep API ----------------
    struct CapsuleSweepQuery {
        // Capsule geometry (Z-up): radius / cylinder height (without caps)
        float  radius{ 0.4f };
        float  height{ 1.2f };
        // Motion from -> to
        float3 fromPos{};
        float3 toPos{};
        quat   rot{};           // orientation (if not identity, rotate capsule)

        CollBits group{ 0x0001 };
        CollBits mask{ 0xFFFF };

        uint32_t ignoreEntity{ 0 }; // exclude self body if provided
        float    allowedPenetration{ 0.02f }; // CCD slop for sweep
    };

    struct SweepHit {
        bool   hit{ false };
        uint32_t entityId{ 0 };
        float3 point{};
        float3 normal{};
        float  fraction{ 1.f };
        bool   startedOverlapping{ false }; // initial overlap at fromPos
    };

    // ---------------- World wrapper ----------------
    class World {
    public:
        struct CreateDesc {
            float3 gravity{ 0,0,-9.81f };
            bool   enableMultithread{ true };
            int    solverPoolSize{ 4 }; // used only if MT build available
        };

        World() = default;
        ~World();

        bool init(const CreateDesc& desc);
        void shutdown();

        // Step simulation (fixed or variable dt OK)
        void step(float dt, int maxSubsteps = 1, float fixedDt = 1.f / 120.f);

        // Rigid bodies -------------------------------------------------------------
        struct BodyHandle { uint32_t id{ 0 }; }; // caller-provided stable id

        BodyHandle addCapsule(uint32_t entityId, float radius, float height,
            const float3& pos, const quat& rot,
            float mass,
            CollBits group = 0x0001, CollBits mask = 0xFFFF,
            bool isKinematic = false);

        bool removeBody(uint32_t entityId);

        // Queries ------------------------------------------------------------------
        RaycastHit raycast(const RaycastQuery& q) const;
        SweepHit   capsuleSweep(const CapsuleSweepQuery& q) const;

        // Accessors ----------------------------------------------------------------
        btDiscreteDynamicsWorld* raw() { return m_world; }
        const btDiscreteDynamicsWorld* raw() const { return m_world; }

        bool setLinearVelocity(uint32_t entityId, float vx, float vy, float vz);
        bool getPose(uint32_t entityId, float3& pos, float& yawZ) const;
        bool setKinematicPose(uint32_t entityId, const float3& pos, float yawZ);
        bool isGrounded(uint32_t entityId, float probe = 0.18f) const;

    private:
        // Bullet core
        btDefaultCollisionConfiguration* m_cfg = nullptr;
        btCollisionDispatcher* m_disp = nullptr;
        btBroadphaseInterface* m_broad = nullptr;
        btConstraintSolver* m_solver = nullptr;
#ifdef RIFT_BULLET_MT
        btConstraintSolverPoolMt* m_solverPool = nullptr; // if MT
#endif
        btDiscreteDynamicsWorld* m_world = nullptr;

        // Lifetime ownership: shapes & motion states
        std::vector<std::unique_ptr<btCollisionShape>> m_shapes;
        std::vector<std::unique_ptr<btMotionState>>    m_motionStates;

        // Map entity -> rigid body
        std::unordered_map<uint32_t, btRigidBody*> m_bodies;
        btRigidBody* getBody(uint32_t entityId) const;
        // Helpers
        static btVector3 toBt(const float3& v) { return { v.x, v.y, v.z }; }
        static btQuaternion toBt(const quat& q) { return { q.x, q.y, q.z, q.w }; }
    };

} // namespace RFPhys