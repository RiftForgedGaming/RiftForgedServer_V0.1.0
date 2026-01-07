// RiftPhysicsAPI.cpp
#include "include/RiftPhysBullet/api/RiftPhysicsAPI.hpp"
#include <algorithm>
#include <cmath>
#include <cassert>

namespace RF::Physics {
    std::unique_ptr<IRiftPhysics> MakeBulletPhysics() {
        return std::make_unique<BulletPhysics>();
    }
    BulletPhysics::BulletPhysics() {
        m_cfg = std::make_unique<btDefaultCollisionConfiguration>();
        m_disp = std::make_unique<btCollisionDispatcher>(m_cfg.get());
        m_broad = std::make_unique<btDbvtBroadphase>();
        m_solver = std::make_unique<btSequentialImpulseConstraintSolver>();
        m_world = std::make_unique<btDiscreteDynamicsWorld>(m_disp.get(), m_broad.get(), m_solver.get(), m_cfg.get());
        m_world->setGravity(btVector3(0.f, -9.81f, 0.f));
    }

    BulletPhysics::~BulletPhysics() {
        for (auto& [_, actor] : m_actors) {
            if (m_world && actor->body) m_world->removeRigidBody(actor->body.get());
        }
        m_actors.clear();
        m_world.reset();
    }

    void BulletPhysics::begin_build() { assert(m_phase == Phase::Sync); m_phase = Phase::Build; }
    void BulletPhysics::end_build() { assert(m_phase == Phase::Build); m_phase = Phase::Simulate; }
    void BulletPhysics::begin_query() { assert(m_phase == Phase::Query); }
    void BulletPhysics::end_query() { assert(m_phase == Phase::Query); m_phase = Phase::Sync; }

    void BulletPhysics::destroy(EID eid) {
        assert(m_phase == Phase::Build);
        auto it = m_actors.find(eid.v);
        if (it != m_actors.end()) {
            btRigidBody* body = it->second->body.get();
            if (body->getBroadphaseHandle()) {
                m_world->getPairCache()->cleanProxyFromPairs(body->getBroadphaseHandle(), m_disp.get());
            }
            m_world->removeRigidBody(body);
            m_actors.erase(it);
        }
    }
    void BulletPhysics::create_dynamic(EID eid, const Pose& pose, float mass) {
        auto actor = std::make_unique<PhysicsActor>(eid);
        actor->shape = std::make_unique<btCapsuleShape>(0.35f, 0.75f);

        btTransform xform;
        xform.setIdentity();
        xform.setOrigin({ pose.x, pose.y, pose.z });
        btQuaternion q;
        q.setRotation({ 0, 1, 0 }, pose.yaw);
        xform.setRotation(q);

        actor->motion = std::make_unique<btDefaultMotionState>(xform);

        btVector3 localInertia(0, 0, 0);
        if (mass > 0.0f) actor->shape->calculateLocalInertia(mass, localInertia);

        btRigidBody::btRigidBodyConstructionInfo info(mass, actor->motion.get(), actor->shape.get(), localInertia);
        actor->body = std::make_unique<btRigidBody>(info);

        // --- DETERMINISTIC OVERRIDES ---
        actor->body->setDamping(0.0f, 0.0f);            // Eliminate drag for Phase 7
        actor->body->setSleepingThresholds(0.0f, 0.0f); // Prevent "Ghosting"
        actor->body->setActivationState(DISABLE_DEACTIVATION); // Force engine to listen to ECS

        // [FIX] Uncommented this to prevent jitter (Conflict with Manual Gravity)
        //actor->body->setFlags(actor->body->getFlags() | BT_DISABLE_WORLD_GRAVITY);

        actor->body->setUserIndex(static_cast<int>(eid.v));
        m_world->addRigidBody(actor->body.get(), 2, 0xFFFF);
        m_actors[eid.v] = std::move(actor);
    }

    void BulletPhysics::step_fixed() {
        assert(m_phase == Phase::Simulate);

        for (auto& [_, actor] : m_actors) {
            if (actor->hasVelocityIntent) {
                actor->body->activate(true);
                btVector3 btVel(actor->pendingVelocity.vx, actor->pendingVelocity.vy, actor->pendingVelocity.vz);

                // Force the velocity and override Bullet's internal damping/drag
                actor->body->setLinearVelocity(btVel);

                // DETERMINISTIC SYNC:
                btTransform xform = actor->body->getWorldTransform();
                actor->body->setInterpolationWorldTransform(xform);
                actor->body->setInterpolationLinearVelocity(btVel);

                actor->body->clearForces();
                actor->hasVelocityIntent = false;
            }
            else {
                if (!actor->body->isStaticObject()) {
                    actor->body->activate(true);
                }
            }

        }

        m_contacts.clear();

        // DETERMINISTIC FIX for Phase 7:
        m_world->stepSimulation(FIXED_DT, 0, FIXED_DT);

        collect_contacts();
        m_phase = Phase::Query;
    }

    // [FIX] Updated signature to include mask
    bool BulletPhysics::capsule_cast(const RF::Vec3& from, const RF::Vec3& to,
        float radius, float halfHeight, EID ignore, RaycastHit& outHit, uint32_t mask) {

        assert(m_phase == Phase::Query);

        // DETERMINISTIC FIX for Phase 9:
        const float kSafetyMargin = 0.05f;
        float effectiveRadius = (radius > kSafetyMargin) ? (radius - kSafetyMargin) : 0.01f;

        float cylinderHeight = (halfHeight * 2.0f) - (radius * 2.0f);
        btCapsuleShape capsule(effectiveRadius, cylinderHeight);

        // Explicitly zero out the margin for the sweep shape
        capsule.setMargin(0.0f);

        btTransform castFrom, castTo;
        castFrom.setIdentity(); castFrom.setOrigin(btVector3(from.x, from.y, from.z));
        castTo.setIdentity();   castTo.setOrigin(btVector3(to.x, to.y, to.z));

        struct ClosestNotMe : public btCollisionWorld::ClosestConvexResultCallback {
            uint32_t ignoreId;
            ClosestNotMe(const btVector3& f, const btVector3& t, uint32_t id)
                : btCollisionWorld::ClosestConvexResultCallback(f, t), ignoreId(id) {}

            btScalar addSingleResult(btCollisionWorld::LocalConvexResult& res, bool normalInWorld) override {
                // Filter using our UserIndex (Entity ID)
                if (res.m_hitCollisionObject->getUserIndex() == static_cast<int>(ignoreId)) {
                    return 1.0f; // Continue sweep
                }
                return btCollisionWorld::ClosestConvexResultCallback::addSingleResult(res, normalInWorld);
            }
        };

        ClosestNotMe cb(castFrom.getOrigin(), castTo.getOrigin(), ignore.v);

        // [FIX] Apply the mask
        cb.m_collisionFilterGroup = btBroadphaseProxy::DefaultFilter;
        cb.m_collisionFilterMask = static_cast<int>(mask);

        // Sweep with 0 allowed penetration for deterministic results
        m_world->convexSweepTest(&capsule, castFrom, castTo, cb, 0.0f);

        if (cb.hasHit()) {
            outHit.hit.v = static_cast<uint32_t>(cb.m_hitCollisionObject->getUserIndex());
            outHit.t = cb.m_closestHitFraction;
            outHit.hx = cb.m_hitPointWorld.x();
            outHit.hy = cb.m_hitPointWorld.y();
            outHit.hz = cb.m_hitPointWorld.z();
            outHit.nx = cb.m_hitNormalWorld.x();
            outHit.ny = cb.m_hitNormalWorld.y();
            outHit.nz = cb.m_hitNormalWorld.z();
            return true;
        }
        return false;
    }

    void BulletPhysics::collect_contacts() {
        int numManifolds = m_disp->getNumManifolds();
        for (int i = 0; i < numManifolds; i++) {
            btPersistentManifold* manifold = m_disp->getManifoldByIndexInternal(i);
            const btCollisionObject* obA = manifold->getBody0();
            const btCollisionObject* obB = manifold->getBody1();
            uint32_t idA = (uint32_t)obA->getUserIndex();
            uint32_t idB = (uint32_t)obB->getUserIndex();

            for (int j = 0; j < manifold->getNumContacts(); j++) {
                btManifoldPoint& pt = manifold->getContactPoint(j);
                if (pt.getDistance() < 0.f) {
                    ContactEvent evt;
                    bool swapped = (idA > idB);
                    evt.a = { swapped ? idB : idA };
                    evt.b = { swapped ? idA : idB };
                    float mult = swapped ? -1.0f : 1.0f;
                    evt.nx = pt.m_normalWorldOnB.x() * mult;
                    evt.ny = pt.m_normalWorldOnB.y() * mult;
                    evt.nz = pt.m_normalWorldOnB.z() * mult;
                    evt.contactIndex = (uint16_t)j;
                    evt.impulse = pt.getAppliedImpulse();
                    evt.lx = pt.m_localPointA.x(); evt.ly = pt.m_localPointA.y(); evt.lz = pt.m_localPointA.z();
                    m_contacts.push_back(evt);
                }
            }
        }
        std::sort(m_contacts.begin(), m_contacts.end(), [](const ContactEvent& l, const ContactEvent& r) {
            if (l.a.v != r.a.v) return l.a.v < r.a.v;
            if (l.b.v != r.b.v) return l.b.v < r.b.v;
            if (l.lx != r.lx) return l.lx < r.lx;
            if (l.ly != r.ly) return l.ly < r.ly;
            return l.lz < r.lz;
            });
    }

    // [FIX] Updated signature to include mask
    bool BulletPhysics::raycast(float ox, float oy, float oz, float dx, float dy, float dz, float maxDist, RaycastHit& outHit, EID ignore, uint32_t mask) {
        assert(m_phase == Phase::Query);
        if ((dx * dx + dy * dy + dz * dz) < EPSILON) return false;

        btVector3 from(ox, oy, oz);
        btVector3 dir(dx, dy, dz);
        btVector3 to = from + dir.normalized() * std::min(maxDist, MAX_RAY_DIST);

        struct IgnoreSelfRay : btCollisionWorld::ClosestRayResultCallback {
            int ignoreIdx;
            IgnoreSelfRay(const btVector3& f, const btVector3& t, int i)
                : btCollisionWorld::ClosestRayResultCallback(f, t), ignoreIdx(i) {}

            btScalar addSingleResult(btCollisionWorld::LocalRayResult& res, bool normalInWorld) override {
                if (res.m_collisionObject && res.m_collisionObject->getUserIndex() == ignoreIdx)
                    return 1.0f; // Skip self
                return ClosestRayResultCallback::addSingleResult(res, normalInWorld);
            }
        };

        IgnoreSelfRay cb(from, to, static_cast<int>(ignore.v));

        // [FIX] Apply the mask
        cb.m_collisionFilterGroup = btBroadphaseProxy::DefaultFilter;
        cb.m_collisionFilterMask = static_cast<int>(mask);

        m_world->rayTest(from, to, cb);

        if (cb.hasHit()) {
            int idx = cb.m_collisionObject->getUserIndex();
            outHit.hit.v = (idx > 0) ? static_cast<uint32_t>(idx) : 0;
            outHit.t = cb.m_closestHitFraction;
            outHit.hx = cb.m_hitPointWorld.x();
            outHit.hy = cb.m_hitPointWorld.y();
            outHit.hz = cb.m_hitPointWorld.z();
            outHit.nx = cb.m_hitNormalWorld.x();
            outHit.ny = cb.m_hitNormalWorld.y();
            outHit.nz = cb.m_hitNormalWorld.z();
            return true;
        }
        return false;
    }

    bool BulletPhysics::raycast_ignored(float ox, float oy, float oz, float dx, float dy, float dz, float maxDist, RaycastHit& outHit, EID ignore) {
        assert(m_phase == Phase::Query);
        if ((dx * dx + dy * dy + dz * dz) < EPSILON) return false;

        btVector3 from(ox, oy, oz);
        btVector3 dir(dx, dy, dz);
        btVector3 to = from + dir.normalized() * std::min(maxDist, MAX_RAY_DIST);

        struct IgnoreSelfRay : btCollisionWorld::ClosestRayResultCallback {
            int ignoreIdx;
            IgnoreSelfRay(const btVector3& f, const btVector3& t, int i)
                : btCollisionWorld::ClosestRayResultCallback(f, t), ignoreIdx(i) {}

            btScalar addSingleResult(btCollisionWorld::LocalRayResult& res, bool normalInWorld) override {
                if (res.m_collisionObject && res.m_collisionObject->getUserIndex() == ignoreIdx)
                    return 1.0f; // Skip self
                return ClosestRayResultCallback::addSingleResult(res, normalInWorld);
            }
        };

        IgnoreSelfRay cb(from, to, static_cast<int>(ignore.v));
        m_world->rayTest(from, to, cb);

        if (cb.hasHit()) {
            int idx = cb.m_collisionObject->getUserIndex();
            outHit.hit.v = (idx > 0) ? static_cast<uint32_t>(idx) : 0;
            outHit.t = cb.m_closestHitFraction;
            return true;
        }
        return false;
    }

    std::vector<SyncState> BulletPhysics::sync_to_state() {
        assert(m_phase == Phase::Sync);
        std::vector<SyncState> out;
        out.reserve(m_actors.size());
        for (const auto& [id, actor] : m_actors) {
            const btTransform& t = actor->body->getWorldTransform();

            out.push_back({ {id}, {
                static_cast<float>(t.getOrigin().x()),
                static_cast<float>(t.getOrigin().y()),
                static_cast<float>(t.getOrigin().z()),
                yaw_from_basis(t.getBasis())
            } });
        }
        std::sort(out.begin(), out.end(), [](const SyncState& a, const SyncState& b) { return a.eid.v < b.eid.v; });
        return out;
    }

    void BulletPhysics::consume_contacts(std::vector<ContactEvent>& out) {
        assert(m_phase == Phase::Query);
        out.clear();
        out.swap(m_contacts);
    }

    void BulletPhysics::set_linear_velocity(EID eid, const Velocity& v) {
        auto it = m_actors.find(eid.v);
        if (it != m_actors.end()) { it->second->pendingVelocity = v; it->second->hasVelocityIntent = true; }
    }

    float BulletPhysics::yaw_from_basis(const btMatrix3x3& b) noexcept {
        btVector3 fwd = b.getColumn(2);
        return std::atan2(fwd.x(), fwd.z());
    }

    void BulletPhysics::create_heightfield(EID eid, const HeightfieldInfo& info, const RF::Vec3& centerW, MaterialId material) {
        assert(m_phase == Phase::Build);

        auto actor = std::make_unique<PhysicsActor>(eid);

        actor->shape = std::make_unique<btHeightfieldTerrainShape>(
            info.width, info.height,
            info.data,
            info.heightScale,
            info.minHeight, info.maxHeight,
            info.upAxis,
            (info.type == HeightSampleType::F32) ? PHY_FLOAT : PHY_SHORT,
            info.flipQuadEdges
        );

        actor->shape->setLocalScaling(btVector3(info.metersPerSampleX, info.metersPerSampleY, info.metersPerSampleZ));

        btTransform trans;
        trans.setIdentity();
        trans.setOrigin(btVector3(centerW.x, centerW.y, centerW.z));

        actor->motion = std::make_unique<btDefaultMotionState>(trans);
        btRigidBody::btRigidBodyConstructionInfo rbInfo(0.0f, actor->motion.get(), actor->shape.get(), btVector3(0, 0, 0));
        actor->body = std::make_unique<btRigidBody>(rbInfo);

        const auto& mat = MaterialTable::Instance().Get(material);
        actor->body->setFriction(mat.mu_dynamic);
        actor->body->setRestitution(mat.restitution);

        actor->body->setUserIndex(static_cast<int>(eid.v));

        m_world->addRigidBody(actor->body.get());
        m_actors[eid.v] = std::move(actor);
    }

    void BulletPhysics::rebase_world(const RF::Vec3& delta) {
        btVector3 btDelta(delta.x, delta.y, delta.z);

        for (auto& [id, actor] : m_actors) {
            btRigidBody* body = actor->body.get();

            btTransform trans = body->getWorldTransform();
            trans.setOrigin(trans.getOrigin() - btDelta);
            body->setWorldTransform(trans);

            if (actor->motion) {
                actor->motion->setWorldTransform(trans);
            }

            if (body->getBroadphaseHandle()) {
                m_world->getBroadphase()->getOverlappingPairCache()->cleanProxyFromPairs(
                    body->getBroadphaseHandle(), m_disp.get());
            }
        }
    }
    Velocity BulletPhysics::get_linear_velocity(EID eid) {
        auto it = m_actors.find(eid.v);
        if (it != m_actors.end() && it->second->body) {
            btVector3 v = it->second->body->getLinearVelocity();
            return { static_cast<float>(v.x()), static_cast<float>(v.y()), static_cast<float>(v.z()) };
        }
        return { 0.0f, 0.0f, 0.0f };
    }
    void* BulletPhysics::get_raw_body(uint32_t eid_v) {
        auto it = m_actors.find(eid_v);
        if (it != m_actors.end() && it->second->body) {
            return static_cast<void*>(it->second->body.get());
        }
        return nullptr;
    }
    void BulletPhysics::teleport_actor(EID eid, const Vec3& pos) {
        auto it = m_actors.find(eid.v);
        if (it != m_actors.end()) {
            btTransform trans = it->second->body->getWorldTransform();
            trans.setOrigin({ pos.x, pos.y, pos.z });
            it->second->body->setWorldTransform(trans);
            it->second->motion->setWorldTransform(trans);
            it->second->body->setLinearVelocity({ 0,0,0 });
        }
    }
} // namespace RF::Physics