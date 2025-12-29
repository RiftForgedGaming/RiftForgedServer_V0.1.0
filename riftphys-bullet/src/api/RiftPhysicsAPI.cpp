// ============================================================================
// File: riftphys-bullet/src/api/RiftPhysicsAPI.cpp
// Canonical: LH + Y-up
//   - Gravity: (0, -9.81, 0)
//   - Yaw: about +Y (radians), +yaw rotates +X toward +Z (LH)
//   - Capsule: btCapsuleShape (Y-aligned)
//   - Heightfield: grid X/Z, height along +Y, upAxis must be 1
// ============================================================================

#include "pch.h"
#include "include/RiftPhysBullet/api/RiftPhysicsAPI.hpp"

#include <BulletCollision/CollisionShapes/btHeightfieldTerrainShape.h>
#include <BulletCollision/CollisionShapes/btCapsuleShape.h>
#include <BulletCollision/NarrowPhaseCollision/btRaycastCallback.h>

#include <unordered_set>
#include <cmath>
#include <algorithm>

namespace RiftPhys {

    // If this ever trips, you've got a macro/alias poisoning the TU.
    static_assert(std::is_class_v<btCapsuleShape>, "btCapsuleShape is not resolving as a class type (name collision/macro).");

    static inline bool finiteQuat(const btQuaternion& q) {
        return std::isfinite((float)q.x()) && std::isfinite((float)q.y()) &&
            std::isfinite((float)q.z()) && std::isfinite((float)q.w());
    }

    btTransform BulletPhysics::toBtXf(const Pose& p) {
        btTransform t; t.setIdentity();
        t.setOrigin(btVector3(p.px, p.py, p.pz));

        // Canon: LH yaw about +Y. Bullet (and most math helpers here) assume RH angle convention.
        // Deterministic conversion: yawRH = -yawLH.
        const btScalar yawRH = btScalar(-p.yaw);

        btQuaternion q;
        // setEulerZYX(z, y, x). Pure yaw about Y => (0, yawRH, 0).
        q.setEulerZYX(btScalar(0), yawRH, btScalar(0));
        t.setRotation(q);
        return t;
    }

    void BulletPhysics::fromBtXf(const btTransform& t, Pose& out) {
        const btVector3 o = t.getOrigin();
        out.px = (float)o.x();
        out.py = (float)o.y();
        out.pz = (float)o.z();

        // Extract RH yaw about Y from basis using local +X projected onto XZ.
        // For RH rotation about Y, first column is approximately (cosθ, 0, -sinθ).
        const btMatrix3x3& b = t.getBasis();
        const float yawRH = std::atan2(-(float)b[2][0], (float)b[0][0]);

        // Convert back to canonical LH yaw.
        out.yaw = -yawRH;
    }

    void BulletPhysics::applyMaterial(btCollisionObject* obj, const PhysMaterial& m) {
        if (!obj) return;
        obj->setFriction(btScalar(m.friction));
        obj->setRestitution(btScalar(m.restitution));
    }

    void BulletPhysics::applyMaterial(btRigidBody* body, const PhysMaterial& m) {
        if (!body) return;
        body->setFriction(btScalar(m.friction));
        body->setRestitution(btScalar(m.restitution));
    }

    btRigidBody* BulletPhysics::getBody(EID eid) const {
        if (!Valid(eid)) return nullptr;
        auto it = m_bodies.find(Key(eid));
        return (it == m_bodies.end()) ? nullptr : it->second;
    }

    btCollisionObject* BulletPhysics::getStatic(EID eid) const {
        if (!Valid(eid)) return nullptr;
        auto it = m_statics.find(Key(eid));
        return (it == m_statics.end()) ? nullptr : it->second;
    }

    const btCollisionObject* BulletPhysics::getAnyObj(EID eid) const {
        if (!Valid(eid)) return nullptr;
        if (auto* b = getBody(eid)) return b;
        return getStatic(eid);
    }

    void BulletPhysics::init() {
        shutdown();

        m_cfg = new btDefaultCollisionConfiguration();
        m_disp = new btCollisionDispatcher(m_cfg);
        m_broad = new btDbvtBroadphase();
        m_solver = new btSequentialImpulseConstraintSolver();
        m_world = new btDiscreteDynamicsWorld(m_disp, m_broad, m_solver, m_cfg);

        // Canonical: Y-up gravity.
        m_world->setGravity(btVector3(0, -9.81f, 0));
    }

    void BulletPhysics::shutdown() {
        if (!m_world) return;

        for (auto& kv : m_bodies) {
            if (!kv.second) continue;
            m_world->removeRigidBody(kv.second);
            delete kv.second;
        }
        m_bodies.clear();

        for (auto& kv : m_statics) {
            if (!kv.second) continue;
            m_world->removeCollisionObject(kv.second);
            delete kv.second;
        }
        m_statics.clear();

        m_motionStates.clear();
        m_shapes.clear();

        delete m_world;  m_world = nullptr;
        delete m_solver; m_solver = nullptr;
        delete m_broad;  m_broad = nullptr;
        delete m_disp;   m_disp = nullptr;
        delete m_cfg;    m_cfg = nullptr;
    }

    void BulletPhysics::removeBody(EID eid) {
        if (!Valid(eid)) return;
        auto it = m_bodies.find(Key(eid));
        if (it == m_bodies.end()) return;

        btRigidBody* rb = it->second;
        if (rb) {
            m_world->removeRigidBody(rb);
            delete rb;
        }
        m_bodies.erase(it);
    }

    void BulletPhysics::removeStatic(EID eid) {
        if (!Valid(eid)) return;
        auto it = m_statics.find(Key(eid));
        if (it == m_statics.end()) return;

        btCollisionObject* obj = it->second;
        if (obj) {
            m_world->removeCollisionObject(obj);
            delete obj;
        }
        m_statics.erase(it);
    }

    void BulletPhysics::destroy(EID eid) {
        if (!m_world || !Valid(eid)) return;
        if (m_bodies.count(Key(eid)))  removeBody(eid);
        if (m_statics.count(Key(eid))) removeStatic(eid);
    }

    EID BulletPhysics::create_static(EID eid, const ShapeDesc& s, const Pose& p) {
        if (!m_world || !Valid(eid)) return kInvalidEid;

        destroy(eid);

        std::unique_ptr<btCollisionShape> shape;
        switch (s.kind) {
        case ShapeKind::Box:
            shape = std::make_unique<btBoxShape>(btVector3(s.x, s.y, s.z));
            break;
        case ShapeKind::Sphere:
            shape = std::make_unique<btSphereShape>(btScalar(s.x));
            break;
        case ShapeKind::Capsule:
            // Canonical capsule: Y-aligned
            shape = std::make_unique<btCapsuleShape>(btScalar(s.x), btScalar(s.y));
            break;
        default:
            return kInvalidEid;
        }

        btTransform xf = toBtXf(p);
        btQuaternion q = xf.getRotation();
        if (!finiteQuat(q) || q.length2() < btScalar(1e-12)) xf.setRotation(btQuaternion(0, 0, 0, 1));
        else { q.normalize(); xf.setRotation(q); }

        btCollisionShape* rawShape = shape.get();
        m_shapes.emplace_back(std::move(shape));

        auto* obj = new btCollisionObject();
        obj->setCollisionShape(rawShape);
        obj->setWorldTransform(xf);
        obj->setUserIndex((int)Key(eid));
        obj->setCollisionFlags(obj->getCollisionFlags() | btCollisionObject::CF_STATIC_OBJECT);

        applyMaterial(obj, s.mat);

        m_world->addCollisionObject(obj, btBroadphaseProxy::StaticFilter, btBroadphaseProxy::AllFilter);
        m_statics[Key(eid)] = obj;

        return eid;
    }

    EID BulletPhysics::create_heightfield(EID eid, const HeightfieldInfo& hf, const Pose& p) {
        if (!m_world || !Valid(eid)) return kInvalidEid;
        if (!hf.data || hf.width <= 1 || hf.height <= 1) return kInvalidEid;

        // Canon enforcement: Y-up only.
        if (hf.upAxis != 1) return kInvalidEid;

        destroy(eid);

        const PHY_ScalarType phyType =
            (hf.type == HeightSampleType::S16) ? PHY_SHORT : PHY_FLOAT;

        auto* shape = new btHeightfieldTerrainShape(
            hf.width, hf.height,
            hf.data,
            btScalar(hf.heightScale),
            btScalar(hf.minHeight),
            btScalar(hf.maxHeight),
            hf.upAxis,   // 1 => Y-up
            phyType,
            hf.flipQuadEdges
        );

        // Canon: grid spans X/Z, height along Y.
        // Scale X by metersPerSampleX, Z by metersPerSampleZ, leave Y at 1.
        shape->setLocalScaling(btVector3(
            btScalar(hf.metersPerSampleX),
            btScalar(hf.metersPerSampleY),
            btScalar(hf.metersPerSampleZ)
        ));

        std::unique_ptr<btCollisionShape> up(shape);
        btTransform xf = toBtXf(p);

        btCollisionShape* rawShape = up.get();
        m_shapes.emplace_back(std::move(up));

        auto* obj = new btCollisionObject();
        obj->setCollisionShape(rawShape);
        obj->setWorldTransform(xf);
        obj->setUserIndex((int)Key(eid));
        obj->setCollisionFlags(obj->getCollisionFlags() | btCollisionObject::CF_STATIC_OBJECT);

        applyMaterial(obj, hf.mat);

        m_world->addCollisionObject(obj, btBroadphaseProxy::StaticFilter, btBroadphaseProxy::AllFilter);
        m_statics[Key(eid)] = obj;

        return eid;
    }

    EID BulletPhysics::create_body(EID eid, const RigidBodyDesc& rb, const Pose& p) {
        if (!m_world || !Valid(eid)) return kInvalidEid;

        destroy(eid);

        std::unique_ptr<btCollisionShape> shape;
        switch (rb.shape.kind) {
        case ShapeKind::Box:
            shape = std::make_unique<btBoxShape>(btVector3(rb.shape.x, rb.shape.y, rb.shape.z));
            break;
        case ShapeKind::Sphere:
            shape = std::make_unique<btSphereShape>(btScalar(rb.shape.x));
            break;
        case ShapeKind::Capsule:
            // Canonical capsule: Y-aligned
            shape = std::make_unique<btCapsuleShape>(btScalar(rb.shape.x), btScalar(rb.shape.y));
            break;
        default:
            return kInvalidEid;
        }

        btTransform xf = toBtXf(p);
        btQuaternion q = xf.getRotation();
        if (!finiteQuat(q) || q.length2() < btScalar(1e-12)) xf.setRotation(btQuaternion(0, 0, 0, 1));
        else { q.normalize(); xf.setRotation(q); }

        btCollisionShape* rawShape = shape.get();
        m_shapes.emplace_back(std::move(shape));

        const bool     isKinematic = rb.kinematic;
        const btScalar useMass = (rb.dynamic && !isKinematic && rb.mass > 0.0f) ? btScalar(rb.mass) : btScalar(0);

        btVector3 inertia(0, 0, 0);
        if (useMass > 0) rawShape->calculateLocalInertia(useMass, inertia);

        auto motion = std::make_unique<btDefaultMotionState>(xf);
        btMotionState* motionRaw = motion.get();
        m_motionStates.emplace_back(std::move(motion));

        btRigidBody::btRigidBodyConstructionInfo ci(useMass, motionRaw, rawShape, inertia);
        auto* body = new btRigidBody(ci);

        body->setWorldTransform(xf);
        body->setUserIndex((int)Key(eid));

        int flags = body->getCollisionFlags();
        if (isKinematic) {
            flags |= btCollisionObject::CF_KINEMATIC_OBJECT;
            body->setActivationState(DISABLE_DEACTIVATION);
        }
        else {
            flags &= ~btCollisionObject::CF_KINEMATIC_OBJECT;
        }
        body->setCollisionFlags(flags);

        applyMaterial(body, rb.shape.mat);

        if (rb.ccd) {
            const btScalar r = btScalar(std::max(0.05f, rb.shape.x));
            body->setCcdSweptSphereRadius(r);
            body->setCcdMotionThreshold(r);
        }

        m_world->addRigidBody(body, btBroadphaseProxy::DefaultFilter, btBroadphaseProxy::AllFilter);
        body->activate(true);

        m_bodies[Key(eid)] = body;
        return eid;
    }

    void BulletPhysics::step(float dt) {
        if (!m_world) return;
        m_world->stepSimulation(dt, 1, dt);
    }

    void BulletPhysics::shift_origin(float dx, float dy, float dz) {
        if (!m_world) return;

        // shift_origin(+delta) means: move all physics objects by -delta
        const btVector3 shift(-btScalar(dx), -btScalar(dy), -btScalar(dz));

        btDispatcher* dispatcher = m_world->getDispatcher();
        btBroadphaseInterface* broad = m_world->getBroadphase();
        btOverlappingPairCache* pairCache = broad ? broad->getOverlappingPairCache() : nullptr;

        for (auto& kv : m_bodies) {
            btRigidBody* rb = kv.second;
            if (!rb) continue;

            btTransform xf = rb->getWorldTransform();
            xf.setOrigin(xf.getOrigin() + shift);

            if (btMotionState* ms = rb->getMotionState()) {
                ms->setWorldTransform(xf);
            }
            rb->setCenterOfMassTransform(xf);

            if (pairCache && rb->getBroadphaseHandle()) {
                pairCache->cleanProxyFromPairs(rb->getBroadphaseHandle(), dispatcher);
            }

            m_world->updateSingleAabb(rb);
            rb->activate(true);
        }

        for (auto& kv : m_statics) {
            btCollisionObject* obj = kv.second;
            if (!obj) continue;

            btTransform xf = obj->getWorldTransform();
            xf.setOrigin(xf.getOrigin() + shift);
            obj->setWorldTransform(xf);

            if (pairCache && obj->getBroadphaseHandle()) {
                pairCache->cleanProxyFromPairs(obj->getBroadphaseHandle(), dispatcher);
            }

            m_world->updateSingleAabb(obj);
        }

        if (broad && dispatcher) {
            broad->calculateOverlappingPairs(dispatcher);
        }
    }

    void BulletPhysics::set_velocity(EID eid, float vx, float vy, float vz) {
        if (auto* rb = getBody(eid)) rb->setLinearVelocity(btVector3(vx, vy, vz));
    }

    void BulletPhysics::set_pose_kinematic(EID eid, const Pose& p) {
        if (!m_world || !Valid(eid)) return;
        btTransform xf = toBtXf(p);

        if (auto* rb = getBody(eid)) {
            if (rb->getMotionState()) rb->getMotionState()->setWorldTransform(xf);
            rb->setCenterOfMassTransform(xf);
            m_world->updateSingleAabb(rb);
            return;
        }
        if (auto* obj = getStatic(eid)) {
            obj->setWorldTransform(xf);
            m_world->updateSingleAabb(obj);
        }
    }

    bool BulletPhysics::get_pose(EID eid, Pose& out) const {
        if (!m_world || !Valid(eid)) return false;

        if (auto* rb = getBody(eid)) {
            fromBtXf(rb->getWorldTransform(), out);
            return true;
        }
        if (auto* obj = getStatic(eid)) {
            fromBtXf(obj->getWorldTransform(), out);
            return true;
        }
        return false;
    }

    struct IgnoreObjRayCB final : btCollisionWorld::ClosestRayResultCallback {
        const btCollisionObject* ignoreObj{ nullptr };
        IgnoreObjRayCB(const btVector3& f, const btVector3& t, const btCollisionObject* ign)
            : btCollisionWorld::ClosestRayResultCallback(f, t), ignoreObj(ign) {}
        btScalar addSingleResult(btCollisionWorld::LocalRayResult& rr, bool normalInWorldSpace) override {
            if (ignoreObj && rr.m_collisionObject == ignoreObj) return btScalar(1.0f);
            return btCollisionWorld::ClosestRayResultCallback::addSingleResult(rr, normalInWorldSpace);
        }
    };

    bool BulletPhysics::raycast(const float* o3, const float* d3_unit, float maxT,
        EID ignoreEid, RayHit& out) {
        if (!m_world) return false;

        btVector3 from(o3[0], o3[1], o3[2]);
        btVector3 dir(d3_unit[0], d3_unit[1], d3_unit[2]);

        const btScalar len = dir.length();
        if (len < btScalar(1e-6)) return false;
        dir /= len;

        btVector3 to = from + dir * btScalar(maxT);

        const btCollisionObject* ign = Valid(ignoreEid) ? getAnyObj(ignoreEid) : nullptr;
        IgnoreObjRayCB cb(from, to, ign);
        cb.m_collisionFilterGroup = btBroadphaseProxy::AllFilter;
        cb.m_collisionFilterMask = btBroadphaseProxy::AllFilter;

        m_world->rayTest(from, to, cb);
        if (!cb.hasHit()) return false;

        out.eid = cb.m_collisionObject
            ? RF::EntityID{ (std::uint32_t)cb.m_collisionObject->getUserIndex() }
        : kInvalidEid;

        out.t = (float)cb.m_closestHitFraction;

        btVector3 hp = cb.m_hitPointWorld;
        btVector3 hn = cb.m_hitNormalWorld; hn.normalize();

        out.px = (float)hp.x(); out.py = (float)hp.y(); out.pz = (float)hp.z();
        out.nx = (float)hn.x(); out.ny = (float)hn.y(); out.nz = (float)hn.z();
        return true;
    }

    struct ClosestNotMeConvexResultCallback final : btCollisionWorld::ClosestConvexResultCallback {
        const btCollisionObject* me{ nullptr };
        ClosestNotMeConvexResultCallback(const btCollisionObject* ignore, const btVector3& from, const btVector3& to)
            : btCollisionWorld::ClosestConvexResultCallback(from, to), me(ignore) {}
        btScalar addSingleResult(btCollisionWorld::LocalConvexResult& r, bool normalInWorldSpace) override {
            if (me && r.m_hitCollisionObject == me) return btScalar(1.f);
            return btCollisionWorld::ClosestConvexResultCallback::addSingleResult(r, normalInWorldSpace);
        }
    };

    bool BulletPhysics::sweep_capsule(float radius, float height,
        const Pose& fromP, const Pose& toP,
        EID ignoreEid,
        SweepHit& out) {
        if (!m_world) return false;

        // Canonical world is Y-up, so capsule must be Y-aligned.
        btCapsuleShape capShape{ btScalar(radius), btScalar(height) };

        const btTransform xfFrom = toBtXf(fromP);
        const btTransform xfTo = toBtXf(toP);

        const btCollisionObject* ign = Valid(ignoreEid) ? getAnyObj(ignoreEid) : nullptr;

        ClosestNotMeConvexResultCallback cb(ign, xfFrom.getOrigin(), xfTo.getOrigin());
        cb.m_collisionFilterGroup = btBroadphaseProxy::AllFilter;
        cb.m_collisionFilterMask = btBroadphaseProxy::AllFilter;

        m_world->convexSweepTest(&capShape, xfFrom, xfTo, cb, btScalar(0.0f));

        if (!cb.hasHit()) return false;

        out.eid = cb.m_hitCollisionObject
            ? RF::EntityID{ (std::uint32_t)cb.m_hitCollisionObject->getUserIndex() }
        : kInvalidEid;

        out.t = (float)cb.m_closestHitFraction;
        out.startedOverlapping = (cb.m_closestHitFraction <= btScalar(1e-6));

        btVector3 hp = cb.m_hitPointWorld;
        btVector3 hn = cb.m_hitNormalWorld; hn.normalize();

        out.px = (float)hp.x(); out.py = (float)hp.y(); out.pz = (float)hp.z();
        out.nx = (float)hn.x(); out.ny = (float)hn.y(); out.nz = (float)hn.z();
        return true;
    }

    void BulletPhysics::fetch_contacts(std::vector<ContactPair>& out) {
        out.clear();
        if (!m_world) return;

        auto* dispatcher = m_world->getDispatcher();
        const int numManifolds = dispatcher->getNumManifolds();
        out.reserve((std::size_t)numManifolds);

        std::unordered_set<std::uint64_t> seen;
        seen.reserve((std::size_t)numManifolds);

        for (int i = 0; i < numManifolds; ++i) {
            btPersistentManifold* m = dispatcher->getManifoldByIndexInternal(i);
            if (!m || m->getNumContacts() == 0) continue;

            const btCollisionObject* a = (const btCollisionObject*)m->getBody0();
            const btCollisionObject* b = (const btCollisionObject*)m->getBody1();

            const EID ea = a ? RF::EntityID{ (std::uint32_t)a->getUserIndex() } : kInvalidEid;
            const EID eb = b ? RF::EntityID{ (std::uint32_t)b->getUserIndex() } : kInvalidEid;
            if (!Valid(ea) || !Valid(eb)) continue;

            const std::uint32_t lo = (ea.v < eb.v) ? ea.v : eb.v;
            const std::uint32_t hi = (ea.v < eb.v) ? eb.v : ea.v;
            const std::uint64_t key = (std::uint64_t(lo) << 32) | std::uint64_t(hi);

            if (seen.insert(key).second) {
                out.push_back(ContactPair{ RF::EntityID{ lo }, RF::EntityID{ hi } });
            }
        }
    }

    std::unique_ptr<IRiftPhysics> MakeBulletPhysics() {
        return std::make_unique<BulletPhysics>();
    }

} // namespace RiftPhys
