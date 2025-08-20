#include "pch.h"
#include "BulletAdapter.hpp" // non-API header (local)
#include <btBulletDynamicsCommon.h>
#include <BulletCollision/CollisionShapes/btHeightfieldTerrainShape.h>
#include <cmath>

using namespace RiftPhys;


static btHeightfieldTerrainShape* MakeHF(const RiftPhys::HeightfieldInfo& hf)
{
    const PHY_ScalarType ty =
        (hf.type == RiftPhys::HeightSampleType::F32) ? PHY_FLOAT : PHY_SHORT;

    const btScalar heightScale =
        (hf.type == RiftPhys::HeightSampleType::F32) ? btScalar(1.0f)
        : btScalar(hf.heightScale);

    auto* shape = new btHeightfieldTerrainShape(
        hf.width, hf.height,
        hf.data,
        heightScale,
        btScalar(hf.minHeight), btScalar(hf.maxHeight),
        hf.upAxis,
        ty,
        hf.flipQuadEdges
    );

    // meters per sample on X/Y; Z already in meters via data/scale
    shape->setLocalScaling(btVector3(hf.metersPerSampleX, hf.metersPerSampleY, 1.0f));
    shape->setUseDiamondSubdivision(true);
    return shape;
}

// Local helpers — stay in .cpp so header doesn't expose Bullet types
static btTransform ToBt(const Pose& p) {
    btTransform t; t.setIdentity();
    t.setOrigin(btVector3(p.px, p.py, p.pz));
    // yaw around Z (Z-up)
    btQuaternion q; q.setEulerZYX(btScalar(p.yaw), 0.0, 0.0);
    t.setRotation(q);
    return t;
}

static void FromBt(const btTransform& t, Pose& out) {
    const btVector3 o = t.getOrigin();
    out.px = static_cast<float>(o.x());
    out.py = static_cast<float>(o.y());
    out.pz = static_cast<float>(o.z());
    // yaw around Z from basis
    const btMatrix3x3& b = t.getBasis();
    out.yaw = std::atan2(static_cast<float>(b[1][0]), static_cast<float>(b[0][0]));
}

btCollisionShape* BulletAdapter::makeShape(const ShapeDesc& s)
{
    switch (s.kind) {
    case ShapeKind::Sphere:     return new btSphereShape(btScalar(s.x));
    case ShapeKind::Box:        return new btBoxShape(btVector3(s.x, s.y, s.z));
    case ShapeKind::Capsule:    return new btCapsuleShape(btScalar(s.x), btScalar(s.y));
    case ShapeKind::Heightfield: {
        const auto* info = reinterpret_cast<const RiftPhys::HeightfieldInfo*>(s.cookedA);
        if (!info || !info->data || info->width <= 1 || info->height <= 1)
            return new btBoxShape(btVector3(1, 1, 0.1f)); // safe fallback
        return MakeHF(*info);
    }
    default: return new btSphereShape(btScalar(0.5f));
    }
}


void BulletAdapter::init() {
    cfg_ = new btDefaultCollisionConfiguration();
    disp_ = new btCollisionDispatcher(cfg_);
    broad_ = new btDbvtBroadphase();
    solver_ = new btSequentialImpulseConstraintSolver();
    world_ = new btDiscreteDynamicsWorld(disp_, broad_, solver_, cfg_);
    // Z-up: gravity on −Z when not “topDown”
    world_->setGravity(topDown_ ? btVector3(0, 0, 0) : btVector3(0, 0, -9.81f));
}

void BulletAdapter::shutdown()
{
    if (!world_) return;

    // No structured bindings — maximizes compatibility
    for (auto it = nodes_.begin(); it != nodes_.end(); ++it) {
        Node& n = it->second;
        if (btRigidBody* rb = btRigidBody::upcast(n.obj)) {
            world_->removeRigidBody(rb);
            if (rb->getMotionState()) delete rb->getMotionState();
            delete rb;
        }
        else if (n.obj) {
            world_->removeCollisionObject(n.obj);
            delete n.obj;
        }
        if (n.shape) delete n.shape;
    }
    nodes_.clear();

    delete world_;  world_ = nullptr;
    delete solver_; solver_ = nullptr;
    delete broad_;  broad_ = nullptr;
    delete disp_;   disp_ = nullptr;
    delete cfg_;    cfg_ = nullptr;
}

uint32_t BulletAdapter::create_static(const ShapeDesc& s, const Pose& p)
{
    btCollisionShape* shape = makeShape(s);
    auto* obj = new btCollisionObject();
    obj->setCollisionShape(shape);

    btTransform t; t.setIdentity();
    if (s.kind == ShapeKind::Heightfield) {
        const auto* hf = reinterpret_cast<const RiftPhys::HeightfieldInfo*>(s.cookedA);
        const float ox = (hf->width - 1) * hf->metersPerSampleX * 0.5f;
        const float oy = (hf->height - 1) * hf->metersPerSampleY * 0.5f;
        t.setOrigin(btVector3(ox, oy, 0.0f)); // center XY
    }
    else {
        t = ToBt(p);
    }
    obj->setWorldTransform(t);
    world_->addCollisionObject(obj);

    const uint32_t id = nextId_++;
    Node n; n.obj = obj; n.shape = shape; n.dynamic = false; n.kinematic = false;
    if (s.kind == ShapeKind::Heightfield)
        n.external_data = reinterpret_cast<const RiftPhys::HeightfieldInfo*>(s.cookedA)->data;
    nodes_.emplace(id, std::move(n));
    return id;
}



uint32_t BulletAdapter::create_body(const RigidBodyDesc& rb, const Pose& p)
{
    btCollisionShape* shape = makeShape(rb.shape);
    btVector3 inertia(0, 0, 0);
    if (rb.dynamic && rb.mass > 0.f) shape->calculateLocalInertia(rb.mass, inertia);

    auto* motion = new btDefaultMotionState(ToBt(p));
    btRigidBody::btRigidBodyConstructionInfo ci(rb.dynamic ? rb.mass : 0.f, motion, shape, inertia);
    btRigidBody* body = new btRigidBody(ci);
    body->setActivationState(DISABLE_DEACTIVATION);
    if (rb.kinematic)
        body->setCollisionFlags(body->getCollisionFlags() | btCollisionObject::CF_KINEMATIC_OBJECT);
    if (rb.ccd) {
        body->setCcdMotionThreshold(0.001f);
        body->setCcdSweptSphereRadius(0.25f);
    }

    world_->addRigidBody(body);

    const uint32_t id = nextId_++;
    Node n; n.obj = body; n.shape = shape; n.dynamic = rb.dynamic; n.kinematic = rb.kinematic;
    nodes_.emplace(id, n);
    return id;
}

void BulletAdapter::destroy(uint32_t eid)
{
    auto it = nodes_.find(eid); if (it == nodes_.end()) return;
    Node n = it->second; nodes_.erase(it);

    if (btRigidBody* rb = btRigidBody::upcast(n.obj)) {
        world_->removeRigidBody(rb);
        if (rb->getMotionState()) delete rb->getMotionState();
        delete rb;
    }
    else if (n.obj) {
        world_->removeCollisionObject(n.obj);
        delete n.obj;
    }
    if (n.shape) delete n.shape;
}

void BulletAdapter::step(float dt)
{
    world_->stepSimulation(dt, 1, dt);
}

void BulletAdapter::set_velocity(uint32_t eid, float vx, float vy, float vz)
{
    auto it = nodes_.find(eid); if (it == nodes_.end()) return;
    if (btRigidBody* rb = btRigidBody::upcast(it->second.obj)) {
        rb->setLinearVelocity(btVector3(vx, vy, vz));
    }
}

void BulletAdapter::set_pose_kinematic(uint32_t eid, const Pose& p)
{
    auto it = nodes_.find(eid); if (it == nodes_.end()) return;
    btTransform t = ToBt(p);
    if (btRigidBody* rb = btRigidBody::upcast(it->second.obj)) {
        if (rb->getMotionState()) rb->getMotionState()->setWorldTransform(t);
        rb->setCenterOfMassTransform(t);
    }
    else if (it->second.obj) {
        it->second.obj->setWorldTransform(t);
    }
}

bool BulletAdapter::raycast(const float* o, const float* d, float maxT, RayHit& out)
{
    btVector3 from(o[0], o[1], o[2]);
    btVector3 to = from + btVector3(d[0], d[1], d[2]) * maxT;
    btCollisionWorld::ClosestRayResultCallback cb(from, to);
    world_->rayTest(from, to, cb);
    if (!cb.hasHit()) return false;
    out.eid = 0;
    out.px = static_cast<float>(cb.m_hitPointWorld.x());
    out.py = static_cast<float>(cb.m_hitPointWorld.y());
    out.pz = static_cast<float>(cb.m_hitPointWorld.z());
    out.nx = static_cast<float>(cb.m_hitNormalWorld.x());
    out.ny = static_cast<float>(cb.m_hitNormalWorld.y());
    out.nz = static_cast<float>(cb.m_hitNormalWorld.z());
    out.t = static_cast<float>(cb.m_closestHitFraction);
    return true;
}

void BulletAdapter::fetch_contacts(std::vector<ContactPair>& out)
{
    out.clear();
    // TODO: iterate manifolds for gameplay events
}

bool BulletAdapter::get_pose(uint32_t eid, Pose& out) const {
    auto it = nodes_.find(eid); if (it == nodes_.end()) return false;
    FromBt(it->second.obj->getWorldTransform(), out);
    return true;
}

