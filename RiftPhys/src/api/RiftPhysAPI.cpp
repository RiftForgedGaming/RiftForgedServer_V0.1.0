// ======================== RiftPhysAPI.cpp ========================
#include "pch.h"
#include "../../include/RiftPhys/RiftPhysAPI.hpp"
#include <BulletCollision/NarrowPhaseCollision/btRaycastCallback.h>
#include <algorithm>
#include <cmath>
#include <iostream>

namespace RFPhys {

    // --------------------- Utility: Closest-not-me sweep callback ---------------------
    namespace detail {
        struct ClosestNotMeConvexResultCallback : public btCollisionWorld::ClosestConvexResultCallback {
            const btCollisionObject* m_me{ nullptr };
            explicit ClosestNotMeConvexResultCallback(const btCollisionObject* me,
                const btVector3& from, const btVector3& to)
                : btCollisionWorld::ClosestConvexResultCallback(from, to), m_me(me) {}

            btScalar addSingleResult(btCollisionWorld::LocalConvexResult& convexResult,
                bool normalInWorldSpace) override {
                if (convexResult.m_hitCollisionObject == m_me) {
                    return btScalar(1.f); // skip self
                }
                return btCollisionWorld::ClosestConvexResultCallback::addSingleResult(convexResult, normalInWorldSpace);
            }
        };
    }

    // --------------------- World impl ---------------------
    World::~World() { shutdown(); }

    bool World::init(const CreateDesc& desc) {
        shutdown();

        m_cfg = new btDefaultCollisionConfiguration();
#ifdef RIFT_BULLET_MT
        m_disp = new btCollisionDispatcherMt(m_cfg);
#else
        m_disp = new btCollisionDispatcher(m_cfg);
#endif

        // Broadphase: DBVT is solid general-purpose
        m_broad = new btDbvtBroadphase();

#ifdef RIFT_BULLET_MT
        if (desc.enableMultithread) {
            m_solverPool = new btConstraintSolverPoolMt(std::max(1, desc.solverPoolSize));
            m_solver = new btSequentialImpulseConstraintSolver();
            m_world = new btDiscreteDynamicsWorldMt(m_disp, m_broad, m_solver, m_solverPool, m_cfg);
        }
        else
#endif
        {
            m_solver = new btSequentialImpulseConstraintSolver();
            m_world = new btDiscreteDynamicsWorld(m_disp, m_broad, m_solver, m_cfg);
        }

        m_world->setGravity(btVector3(desc.gravity.x, desc.gravity.y, desc.gravity.z));

        return true;
    }

    void World::shutdown() {
        if (!m_world) return;

        // Remove bodies from world (Bullet will not delete them for us).
        for (auto& kv : m_bodies) {
            btRigidBody* rb = kv.second;
            if (rb) {
                m_world->removeRigidBody(rb);
                delete rb->getMotionState();
                delete rb;
            }
        }
        m_bodies.clear();

        // Shapes/motion states we owned
        m_motionStates.clear();
        m_shapes.clear();

        // Core objects
        delete m_world;        m_world = nullptr;
#ifdef RIFT_BULLET_MT
        delete m_solverPool;   m_solverPool = nullptr;
#endif
        delete m_solver;       m_solver = nullptr;
        delete m_broad;        m_broad = nullptr;
        delete m_disp;         m_disp = nullptr;
        delete m_cfg;          m_cfg = nullptr;
    }

    void World::step(float dt, int maxSubsteps, float fixedDt) {
        if (!m_world) return;
        m_world->stepSimulation(dt, maxSubsteps, fixedDt);
    }

    World::BodyHandle World::addCapsule(uint32_t entityId, float radius, float height,
        const float3& pos, const quat& rot,
        float mass, CollBits group, CollBits mask,
        bool isKinematic)
    {
        // Keep shape alive for lifetime of body
        auto shapeUP = std::make_unique<btCapsuleShapeZ>(radius, height);
        btCollisionShape* shape = shapeUP.get();
        m_shapes.emplace_back(std::move(shapeUP));

        // ---- Build a *safe* initial transform
        btTransform xf; xf.setIdentity();

        // position: guard against non-finite
        const auto finite = [](float v) { return std::isfinite(v) ? v : 0.0f; };
        xf.setOrigin(btVector3(finite(pos.x), finite(pos.y), finite(pos.z)));

        // rotation: sanitize and normalize; fall back to identity on degenerate/NaN
        btQuaternion q = toBt(rot); // your converter
        const bool qFinite = std::isfinite(q.x()) && std::isfinite(q.y()) &&
            std::isfinite(q.z()) && std::isfinite(q.w());
        if (!qFinite) {
            q = btQuaternion(0, 0, 0, 1);
        }
        else {
            btScalar l2 = q.length2();
            if (!(l2 > btScalar(1e-12))) { // handles 0 and NaN
                q = btQuaternion(0, 0, 0, 1);
            }
            else {
                q.normalize();
            }
        }
        xf.setRotation(q);

        // ---- Mass/inertia (kinematic => zero mass)
        const btScalar useMass = isKinematic ? btScalar(0) : btScalar(mass);
        btVector3 inertia(0, 0, 0);
        if (useMass > 0) shape->calculateLocalInertia(useMass, inertia);

        // ---- Motion state WITH the intended transform
        auto* motion = new btDefaultMotionState(xf);

        btRigidBody::btRigidBodyConstructionInfo ci(useMass, motion, shape, inertia);
        auto* body = new btRigidBody(ci);

        // Make sure body *actually* starts at xf
        body->setWorldTransform(xf);
        body->setInterpolationWorldTransform(xf);

        // Tag with game eid for lookups
        body->setUserIndex(static_cast<int>(entityId));

        // Gameplay tuning
        body->setAngularFactor(btVector3(0, 0, 1));
        body->setDamping(0.05f, 0.10f);

        // Flags: ensure contact, handle kinematic
        int flags = body->getCollisionFlags();
        flags &= ~btCollisionObject::CF_NO_CONTACT_RESPONSE;
        if (isKinematic) {
            flags |= btCollisionObject::CF_KINEMATIC_OBJECT;
            body->setActivationState(DISABLE_DEACTIVATION);
        }
        else {
            flags &= ~btCollisionObject::CF_KINEMATIC_OBJECT;
        }
        body->setCollisionFlags(flags);

        // Light CCD helps a lot on HF edges
        body->setCcdSweptSphereRadius(btScalar(radius * 0.5f));
        body->setCcdMotionThreshold(btScalar(radius * 0.5f));

        // ---- Add with sane filter defaults (Default collides with Static)
        const short grp = group ? static_cast<short>(group) : btBroadphaseProxy::DefaultFilter;
        const short msk = mask ? static_cast<short>(mask) : btBroadphaseProxy::AllFilter;
        m_world->addRigidBody(body, grp, msk);

        // Wake it & clear any stale forces
        body->activate(true);
        body->forceActivationState(ACTIVE_TAG);
        body->clearForces();

        // Track
        m_bodies[entityId] = body;

        // Debug: prove it’s in the world with a valid transform & filters
        if (auto* h = body->getBroadphaseHandle()) {
            const btVector3 o = body->getWorldTransform().getOrigin();
            std::cout << "[capsule] eid=" << entityId
                << " at (" << o.x() << "," << o.y() << "," << o.z() << ")"
                << " grp=" << h->m_collisionFilterGroup
                << " msk=" << h->m_collisionFilterMask
                << " flags=" << body->getCollisionFlags()
                << " invMass=" << body->getInvMass()
                << "\n";
        }
        return BodyHandle{ entityId };
    }


    bool World::removeBody(uint32_t entityId) {
        auto it = m_bodies.find(entityId);
        if (it == m_bodies.end()) return false;
        btRigidBody* rb = it->second;
        m_world->removeRigidBody(rb);
        if (rb) {
            delete rb->getMotionState();
            delete rb;
        }
        m_bodies.erase(it);
        return true;
    }

    RaycastHit World::raycast(const RaycastQuery& q) const {
        RaycastHit out{};

        btVector3 from = toBt(q.origin);
        // Normalize dir safely
        btVector3 d(q.dir.x, q.dir.y, q.dir.z);
        btScalar len = d.length();
        if (len < btScalar(1e-6)) return out; // invalid direction
        d /= len;
        btVector3 to = from + d * btScalar(q.maxDist);

        btCollisionWorld::ClosestRayResultCallback cb(from, to);
        cb.m_collisionFilterGroup = q.group;
        cb.m_collisionFilterMask = q.mask;
        if (q.backfaceCulling) cb.m_flags |= btTriangleRaycastCallback::kF_FilterBackfaces;

        // Optional: ignore a specific rigid body (owner)
        const btRigidBody* ignore = nullptr;
        if (q.ignoreEntity) {
            auto it = m_bodies.find(q.ignoreEntity);
            if (it != m_bodies.end()) ignore = it->second;
        }

        // Custom pre-filter by swapping out the rayTest if we want to skip 'ignore'
        // Strategy: do a normal rayTest; if the closest is the ignored one, temporarily disable and retry.
        m_world->rayTest(from, to, cb);

        if (cb.hasHit() && ignore && cb.m_collisionObject == ignore) {
            // Temporarily disable the ignored object and re-test
            const_cast<btRigidBody*>(ignore)->setCollisionFlags(ignore->getCollisionFlags() | btCollisionObject::CF_NO_CONTACT_RESPONSE);
            btCollisionWorld::ClosestRayResultCallback cb2(from, to);
            cb2.m_collisionFilterGroup = q.group;
            cb2.m_collisionFilterMask = q.mask;
            if (q.backfaceCulling) cb2.m_flags |= btTriangleRaycastCallback::kF_FilterBackfaces;
            m_world->rayTest(from, to, cb2);
            const_cast<btRigidBody*>(ignore)->setCollisionFlags(ignore->getCollisionFlags() & ~btCollisionObject::CF_NO_CONTACT_RESPONSE);
            if (!cb2.hasHit()) return out;
            out.hit = true;
            out.fraction = cb2.m_closestHitFraction;
            btVector3 hitN = cb2.m_hitNormalWorld; hitN.normalize();
            btVector3 hitP = cb2.m_hitPointWorld;
            out.normal = { (float)hitN.x(), (float)hitN.y(), (float)hitN.z() };
            out.point = { (float)hitP.x(), (float)hitP.y(), (float)hitP.z() };
            // Map body -> entity id (reverse lookup)
            uint32_t id = 0; for (auto& kv : m_bodies) if (kv.second == cb2.m_collisionObject) { id = kv.first; break; }
            out.entityId = id;
            return out;
        }

        if (!cb.hasHit()) return out;

        out.hit = true;
        out.fraction = cb.m_closestHitFraction;
        btVector3 hitN = cb.m_hitNormalWorld; hitN.normalize();
        btVector3 hitP = cb.m_hitPointWorld;
        out.normal = { (float)hitN.x(), (float)hitN.y(), (float)hitN.z() };
        out.point = { (float)hitP.x(), (float)hitP.y(), (float)hitP.z() };
        uint32_t id = 0; for (auto& kv : m_bodies) if (kv.second == cb.m_collisionObject) { id = kv.first; break; }
        out.entityId = id;
        return out;
    }

    SweepHit World::capsuleSweep(const CapsuleSweepQuery& q) const {
        SweepHit out{};

        btCapsuleShapeZ capsule(q.radius, q.height);

        btTransform from; from.setIdentity();
        from.setOrigin(toBt(q.fromPos));
        from.setRotation(toBt(q.rot));

        btTransform to; to.setIdentity();
        to.setOrigin(toBt(q.toPos));
        to.setRotation(toBt(q.rot));

        const btRigidBody* ignore = nullptr;
        if (q.ignoreEntity) {
            auto it = m_bodies.find(q.ignoreEntity);
            if (it != m_bodies.end()) ignore = it->second;
        }

        detail::ClosestNotMeConvexResultCallback cb(ignore, from.getOrigin(), to.getOrigin());
        cb.m_collisionFilterGroup = q.group;
        cb.m_collisionFilterMask = q.mask;

        // Use the overload that takes allowed penetration as an argument
        m_world->convexSweepTest(&capsule, from, to, cb, btScalar(q.allowedPenetration));


        if (!cb.hasHit()) return out;

        out.hit = true;
        out.fraction = cb.m_closestHitFraction;
        btVector3 hitN = cb.m_hitNormalWorld; hitN.normalize();
        btVector3 hitP = cb.m_hitPointWorld;
        out.normal = { (float)hitN.x(), (float)hitN.y(), (float)hitN.z() };
        out.point = { (float)hitP.x(), (float)hitP.y(), (float)hitP.z() };
        uint32_t id = 0; for (auto& kv : m_bodies) if (kv.second == cb.m_hitCollisionObject) { id = kv.first; break; }
        out.entityId = id;

        // Detect starting overlap: when sweep starts inside another shape, Bullet reports fraction=0
        out.startedOverlapping = (cb.m_closestHitFraction <= btScalar(1e-6));
        return out;
    }

    btRigidBody* RFPhys::World::getBody(uint32_t id) const {
        auto it = m_bodies.find(id);
        return (it == m_bodies.end()) ? nullptr : it->second;
    }

    bool RFPhys::World::setLinearVelocity(uint32_t id, float vx, float vy, float vz) {
        if (btRigidBody* rb = getBody(id)) { rb->setLinearVelocity(btVector3(vx, vy, vz)); return true; }
        return false;
    }

    bool RFPhys::World::getPose(uint32_t id, float3& pos, float& yawZ) const {
        if (btRigidBody* rb = getBody(id)) {
            const btTransform& t = rb->getWorldTransform();
            const btVector3 o = t.getOrigin();
            pos = { (float)o.x(), (float)o.y(), (float)o.z() };
            const btMatrix3x3& b = t.getBasis();
            yawZ = std::atan2((float)b[1][0], (float)b[0][0]);
            return true;
        }
        return false;
    }

    bool RFPhys::World::setKinematicPose(uint32_t id, const float3& p, float yawZ) {
        if (btRigidBody* rb = getBody(id)) {
            btTransform t; t.setIdentity();
            t.setOrigin(btVector3(p.x, p.y, p.z));
            btQuaternion q; q.setEulerZYX(btScalar(yawZ), 0, 0);
            t.setRotation(q);
            if (rb->getMotionState()) rb->getMotionState()->setWorldTransform(t);
            rb->setCenterOfMassTransform(t);
            if (m_world) m_world->updateSingleAabb(rb);
            return true;
        }
        return false;
    }

    bool RFPhys::World::isGrounded(uint32_t id, float probe) const {
        if (!m_world) return false;
        if (btRigidBody* rb = getBody(id)) {
            btVector3 from = rb->getWorldTransform().getOrigin();
            btVector3 to = from - btVector3(0, 0, probe);
            btCollisionWorld::ClosestRayResultCallback cb(from, to);
            m_world->rayTest(from, to, cb);
            return cb.hasHit();
        }
        return false;
    }

} // namespace RFPhys