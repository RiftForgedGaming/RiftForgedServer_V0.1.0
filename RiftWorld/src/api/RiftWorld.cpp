#include "pch.h"
#include "../../include/RiftWorld/RiftWorld.hpp"
#include <BulletCollision/CollisionShapes/btHeightfieldTerrainShape.h>
#include <btBulletDynamicsCommon.h>
#include <algorithm>
#include <cmath>
#include <chrono>
#include <iostream>
#include <unordered_map>
#include <unordered_set>

#ifndef NOMINMAX
#define NOMINMAX
#endif

namespace {

    // ----- helpers -----
    static inline btDiscreteDynamicsWorld* raw_world(RFPhys::World& w) {
        return static_cast<btDiscreteDynamicsWorld*>(w.raw());
    }

    static inline btTransform to_bt(const RiftWorld::Pose& pose) {
        // Z-up yaw, then X pitch, then Y roll (adjust order if your convention differs)
        btQuaternion qz(btVector3(0, 0, 1), pose.r.yaw);
        btQuaternion qx(btVector3(1, 0, 0), pose.r.pitch);
        btQuaternion qy(btVector3(0, 1, 0), pose.r.roll);
        btQuaternion q = qz * qx * qy;
        btTransform t; t.setIdentity();
        t.setOrigin(btVector3(pose.p.x, pose.p.y, pose.p.z));
        t.setRotation(q);
        return t;
    }

    static inline RiftWorld::Vec3 norm_or(const RiftWorld::Vec3& d, const RiftWorld::Vec3& fallback) {
        const float len2 = d.x * d.x + d.y * d.y + d.z * d.z;
        if (len2 < 1e-8f) return fallback;
        const float inv = 1.0f / std::sqrt((std::max)(1e-8f, len2));
        return { d.x * inv, d.y * inv, d.z * inv };
    }

    static inline bool aabb_overlap(const btVector3& aMin, const btVector3& aMax,
        const btVector3& bMin, const btVector3& bMax) {
        return (aMin.x() <= bMax.x() && aMax.x() >= bMin.x()) &&
            (aMin.y() <= bMax.y() && aMax.y() >= bMin.y()) &&
            (aMin.z() <= bMax.z() && aMax.z() >= bMin.z());
    }

    static inline int64_t chunk_key_hash(int cx, int cy) {
        return (static_cast<int64_t>(cx) << 32) ^ (static_cast<uint32_t>(cy));
    }

} // anon

namespace RiftWorld {

    // ============ WorldImpl (concrete) ============
    class WorldImpl final : public IRiftWorld {
    public:
        WorldImpl(RF::RiftState& state, RFPhys::World& phys)
            : state_(state), phys_(phys), nextId_(1) {
        }

        // ------- Terrain & Static --------
        ShapeInfo AddHeightfieldTile(const ChunkKey& key,
            const HeightfieldDesc& hf,
            const Pose& pose,
            const Material& mat) override
        {
            auto* w = raw_world(phys_); if (!w) return {};
            if (hf.width <= 1 || hf.height <= 1 ||
                hf.samples.size() != static_cast<size_t>(hf.width * hf.height)) return {};

            // Keep a copy of samples alive (Bullet references this memory)
            Stored s{};
            s.kind = ShapeKind::TerrainHF;
            s.dynamic = false;
            s.key = key;
            s.hfData = hf.samples;

            float minH = s.hfData[0], maxH = s.hfData[0];
            for (float v : s.hfData) { minH = std::min(minH, v); maxH = std::max(maxH, v); }

            // NOTE: order is (width, height) — X then Y for Z-up
            const bool flipQuadEdges = true;
            auto* shape = new btHeightfieldTerrainShape(
                hf.width, hf.height,
                static_cast<const void*>(s.hfData.data()),
                /*heightScale (ignored for float)*/ 1.0f,
                minH, maxH,
                /*upAxis*/ 2,
                PHY_FLOAT,
                flipQuadEdges
            );

            // Height values are already in "meters"; scaleXY = meters-per-sample, scaleZ = meters-per-height-unit
            shape->setLocalScaling(btVector3(hf.scaleXZ, hf.scaleXZ, hf.scaleY));
            shape->setMargin(btScalar(0.04));               // small but non-zero is friendlier
            shape->setUseDiamondSubdivision(true);          // stabler contact patches

            btTransform tr = to_bt(pose);
            auto* motion = new btDefaultMotionState(tr);

            btRigidBody::btRigidBodyConstructionInfo ci(/*mass*/0.0f, motion, shape);
            auto* body = new btRigidBody(ci);
            body->setFriction(mat.friction);
            body->setRestitution(mat.restitution);

            // Ensure true static collider with contact response
            int flags = body->getCollisionFlags();
            flags |= btCollisionObject::CF_STATIC_OBJECT;
            flags &= ~btCollisionObject::CF_KINEMATIC_OBJECT;
            flags &= ~btCollisionObject::CF_NO_CONTACT_RESPONSE;
            body->setCollisionFlags(flags);

            // Add with canonical filters so everything collides with it
            w->addRigidBody(body, btBroadphaseProxy::StaticFilter, btBroadphaseProxy::AllFilter);
            w->updateSingleAabb(body);

            s.id = nextId_++;
            s.shape = shape;
            s.obj = body;
            shapes_.emplace(s.id, std::move(s));
            objToId_[body] = s.id;
            chunkIndex_.emplace(chunk_key_hash(key.cx, key.cy), s.id);

            if (auto* h = body->getBroadphaseHandle()) {
                std::cout << "[terrain] flags=" << body->getCollisionFlags()
                    << " group=" << h->m_collisionFilterGroup
                    << " mask=" << h->m_collisionFilterMask << "\n";
            }

            return { s.id, ShapeKind::TerrainHF, false, std::nullopt };
        }


        ShapeInfo AddTriMeshBVH(const ChunkKey& key,
            const TriMeshDesc& mesh,
            const Material& mat) override {
            auto* w = raw_world(phys_); if (!w) return {};
            if (mesh.indices.size() < 3 || mesh.vertices.empty()) return {};

            Stored s{};
            s.kind = ShapeKind::TriMeshBVH;
            s.dynamic = false;
            s.key = key;

            // Own Bullet-friendly arrays
            s.triIndices.resize(mesh.indices.size());
            for (size_t i = 0; i < mesh.indices.size(); ++i) s.triIndices[i] = static_cast<int>(mesh.indices[i]);

            s.triVerts.resize(mesh.vertices.size() * 3);
            for (size_t i = 0; i < mesh.vertices.size(); ++i) {
                s.triVerts[i * 3 + 0] = mesh.vertices[i].x;
                s.triVerts[i * 3 + 1] = mesh.vertices[i].y;
                s.triVerts[i * 3 + 2] = mesh.vertices[i].z;
            }

            const int numTriangles = static_cast<int>(s.triIndices.size() / 3);
            const int numVerts = static_cast<int>(mesh.vertices.size());

            s.triArray = std::make_unique<btTriangleIndexVertexArray>(
                numTriangles,
                s.triIndices.data(), 3 * static_cast<int>(sizeof(int)),
                numVerts,
                s.triVerts.data(), 3 * static_cast<int>(sizeof(btScalar))
            );

            auto* shape = new btBvhTriangleMeshShape(s.triArray.get(), true);
            auto tr = to_bt(mesh.pose);
            auto* motion = new btDefaultMotionState(tr);
            btRigidBody::btRigidBodyConstructionInfo ci(0.0f, motion, shape);
            auto* body = new btRigidBody(ci);
            body->setFriction(mat.friction);
            body->setRestitution(mat.restitution);

            w->addRigidBody(body);

            s.id = nextId_++;
            s.shape = shape;
            s.obj = body;
            shapes_.emplace(s.id, std::move(s));
            objToId_[body] = s.id;
            chunkIndex_.emplace(chunk_key_hash(key.cx, key.cy), s.id);

            return { s.id, ShapeKind::TriMeshBVH, false, std::nullopt };
        }

        // ------- Primitives -------
        ShapeInfo AddBox(const ChunkKey& key, const BoxDesc& box, const Pose& pose,
            const Material& mat, const Body& bodyCfg) override {
            return addPrimitive(key, new btBoxShape(btVector3(box.halfExtents.x, box.halfExtents.y, box.halfExtents.z)),
                pose, mat, bodyCfg, ShapeKind::Box);
        }

        ShapeInfo AddSphere(const ChunkKey& key, const SphereDesc& sph, const Pose& pose,
            const Material& mat, const Body& bodyCfg) override {
            return addPrimitive(key, new btSphereShape(sph.radius), pose, mat, bodyCfg, ShapeKind::Sphere);
        }

        ShapeInfo AddCapsule(const ChunkKey& key, const CapsuleDesc& cap, const Pose& pose,
            const Material& mat, const Body& bodyCfg) override {
            // Bullet capsule height = cylinder section length (full, not half)
            return addPrimitive(key, new btCapsuleShapeZ(cap.radius, cap.halfHeight * 2.0f),
                pose, mat, bodyCfg, ShapeKind::Capsule);
        }

        ShapeInfo AddCylinder(const ChunkKey& key, const CylinderDesc& cyl, const Pose& pose,
            const Material& mat, const Body& bodyCfg) override {
            return addPrimitive(key, new btCylinderShapeZ(btVector3(cyl.radius, cyl.radius, cyl.halfHeight)),
                pose, mat, bodyCfg, ShapeKind::Cylinder);
        }

        // ------- Lifecycle -------
        bool RemoveShape(ShapeId id) override {
            auto it = shapes_.find(id);
            if (it == shapes_.end()) return false;
            auto& s = it->second;

            auto* w = raw_world(phys_); if (w && s.obj) {
                if (btRigidBody* rb = btRigidBody::upcast(s.obj)) w->removeRigidBody(rb);
                else w->removeCollisionObject(s.obj);
            }

            objToId_.erase(s.obj);

            // Free Bullet allocations
            if (btRigidBody* rb = btRigidBody::upcast(s.obj)) {
                delete rb->getMotionState();
            }
            delete s.obj;
            delete s.shape;

            // Remove from chunk index
            const auto h = chunk_key_hash(s.key.cx, s.key.cy);
            auto range = chunkIndex_.equal_range(h);
            for (auto p = range.first; p != range.second; ) {
                if (p->second == id) p = chunkIndex_.erase(p); else ++p;
            }

            shapes_.erase(it);
            return true;
        }

        void RemoveChunk(const ChunkKey& key) override {
            const auto h = chunk_key_hash(key.cx, key.cy);
            auto range = chunkIndex_.equal_range(h);
            // collect first to avoid iterator invalidation complexities
            std::vector<ShapeId> toDel;
            for (auto p = range.first; p != range.second; ++p) toDel.push_back(p->second);
            for (auto sid : toDel) RemoveShape(sid);
        }

        // ------- Queries & helpers -------
        RayHit RaycastFirst(const Vec3& from, const Vec3& dir, float range,
            std::optional<uint32_t> ignoreEid,
            bool dynamicOnly) const override {
            RayHit out{};
            auto* w = raw_world(phys_); if (!w) return out;

            const auto dN = norm_or(dir, Vec3{ 1,0,0 });
            const btVector3 bFrom(from.x, from.y, from.z);
            const btVector3 bTo = bFrom + btVector3(dN.x, dN.y, dN.z) * range;

            btCollisionWorld::AllHitsRayResultCallback cb(bFrom, bTo);
            w->rayTest(bFrom, bTo, cb);
            if (!cb.hasHit()) return out;

            int best = -1;
            btScalar bestFrac = 1e9f;
            const int n = cb.m_collisionObjects.size();
            for (int i = 0; i < n; ++i) {
                const btCollisionObject* obj = cb.m_collisionObjects[i];
                if (dynamicOnly) {
                    const btRigidBody* rb = btRigidBody::upcast(const_cast<btCollisionObject*>(obj));
                    if (!rb || rb->isStaticOrKinematicObject()) continue;
                }
                // ignore by EID if the object is a rigidbody with userIndex
                if (const btRigidBody* rb = btRigidBody::upcast(const_cast<btCollisionObject*>(obj))) {
                    if (ignoreEid && static_cast<uint32_t>(rb->getUserIndex()) == *ignoreEid) continue;
                }

                const btScalar f = cb.m_hitFractions[i];
                if (f < bestFrac) { bestFrac = f; best = i; }
            }
            if (best < 0) return out;

            const btCollisionObject* obj = cb.m_collisionObjects[best];
            const btVector3 hp = cb.m_hitPointWorld[best];
            const btVector3 hn = cb.m_hitNormalWorld[best];

            out.hit = true;
            out.point = { (float)hp.x(), (float)hp.y(), (float)hp.z() };
            out.normal = { (float)hn.x(), (float)hn.y(), (float)hn.z() };
            out.fraction = static_cast<float>(bestFrac);

            // map to ShapeId + eid if possible
            auto it = objToId_.find(obj);
            if (it != objToId_.end()) out.shape = it->second;

            if (const btRigidBody* rb = btRigidBody::upcast(const_cast<btCollisionObject*>(obj))) {
                out.eid = static_cast<uint32_t>(rb->getUserIndex());
            }
            return out;
        }

        std::optional<float> SampleHeightApprox(const Vec3& worldXY, float maxDrop) const override {
            const Vec3 from{ worldXY.x, worldXY.y, worldXY.z + maxDrop };
            const Vec3 dir{ 0,0,-1 };
            auto hit = RaycastFirst(from, dir, maxDrop * 2.0f, std::nullopt, false);
            if (!hit.hit) return std::nullopt;
            return hit.point.z;
        }

        void QueryAABB(const Vec3& min, const Vec3& max, std::vector<ShapeId>& out) const override {
            btVector3 qMin(min.x, min.y, min.z), qMax(max.x, max.y, max.z);
            for (const auto& [id, s] : shapes_) {
                if (!s.shape || !s.obj) continue;
                btVector3 aMin, aMax;
                btTransform tr;
                if (const btRigidBody* rb = btRigidBody::upcast(s.obj)) tr = rb->getWorldTransform();
                else tr = s.obj->getWorldTransform();
                s.shape->getAabb(tr, aMin, aMax);
                if (aabb_overlap(aMin, aMax, qMin, qMax)) out.push_back(id);
            }
        }

        bool SetVelocity(RF::EntityID eid, const Vec3& v) override {
            if (auto* w = raw_world(phys_)) {
                // Find rigidbody by eid userIndex
                auto& arr = w->getCollisionObjectArray();
                for (int i = 0, n = arr.size(); i < n; ++i) {
                    if (auto* rb = btRigidBody::upcast(arr[i])) {
                        if (static_cast<uint32_t>(rb->getUserIndex()) == eid.v) {
                            rb->setLinearVelocity(btVector3(v.x, v.y, v.z));
                            rb->activate(true);
                            return true;
                        }
                    }
                }
            }
            return false;
        }

        bool ApplyImpulse(RF::EntityID eid, const Vec3& impulse) override {
            if (auto* w = raw_world(phys_)) {
                auto& arr = w->getCollisionObjectArray();
                for (int i = 0, n = arr.size(); i < n; ++i) {
                    if (auto* rb = btRigidBody::upcast(arr[i])) {
                        if (static_cast<uint32_t>(rb->getUserIndex()) == eid.v) {
                            rb->applyCentralImpulse(btVector3(impulse.x, impulse.y, impulse.z));
                            rb->activate(true);
                            return true;
                        }
                    }
                }
            }
            return false;
        }

        RF::RiftState& state() override { return state_; }
        RFPhys::World& phys()  override { return phys_; }

    private:
        struct Stored {
            ShapeId   id{ kInvalidShape };
            ShapeKind kind{ ShapeKind::Box };
            bool      dynamic{ false };
            ChunkKey  key{};
            btCollisionShape* shape{ nullptr };
            btCollisionObject* obj{ nullptr }; // rb or collision object
            std::optional<RF::EntityID> eid;

            // ownership for special cases
            std::vector<float> hfData; // heightfield storage

            // triangle mesh storage
            std::unique_ptr<btTriangleIndexVertexArray> triArray;
            std::vector<int>       triIndices;
            std::vector<btScalar>  triVerts;
        };

        ShapeInfo addPrimitive(const ChunkKey& key,
            btCollisionShape* shape,
            const Pose& pose,
            const Material& mat,
            const Body& bodyCfg,
            ShapeKind kind) {
            auto* w = raw_world(phys_); if (!w) { delete shape; return {}; }

            btTransform tr = to_bt(pose);
            auto* motion = new btDefaultMotionState(tr);

            btVector3 inertia(0, 0, 0);
            const bool isDynamic = (bodyCfg.mass > 0.0f);
            if (isDynamic) shape->calculateLocalInertia(bodyCfg.mass, inertia);

            btRigidBody::btRigidBodyConstructionInfo ci(bodyCfg.mass, motion, shape, inertia);
            auto* rb = new btRigidBody(ci);
            rb->setFriction(mat.friction);
            rb->setRestitution(mat.restitution);

            if (bodyCfg.eid.has_value()) {
                rb->setUserIndex(static_cast<int>(bodyCfg.eid->v));
            }

            rb->setLinearVelocity(btVector3(bodyCfg.linearVel.x, bodyCfg.linearVel.y, bodyCfg.linearVel.z));
            rb->setAngularVelocity(btVector3(bodyCfg.angularVel.x, bodyCfg.angularVel.y, bodyCfg.angularVel.z));

            w->addRigidBody(rb);
            // --- after rb created and basic props set ---
            int dFlags = rb->getCollisionFlags();
            dFlags &= ~btCollisionObject::CF_NO_CONTACT_RESPONSE;
            dFlags &= ~btCollisionObject::CF_KINEMATIC_OBJECT;   // we want dynamic contact
            rb->setCollisionFlags(dFlags);

            // CCD helps on steep or thin features
            btScalar rGuess = btScalar(0.5); // tweak per shape (e.g., 0.5 * capsule radius)
            rb->setCcdSweptSphereRadius(rGuess);
            rb->setCcdMotionThreshold(rGuess);

            // Add with default/all filters (or your own), ensuring overlap with StaticFilter
            w->addRigidBody(rb, btBroadphaseProxy::DefaultFilter, btBroadphaseProxy::AllFilter);

            // Debug: confirm broadphase filters
            if (auto* h = rb->getBroadphaseHandle()) {
                std::cout << "[dyn] group=" << h->m_collisionFilterGroup
                    << " mask=" << h->m_collisionFilterMask
                    << " flags=" << rb->getCollisionFlags() << "\n";
            }

            Stored s{};
            s.id = nextId_++;
            s.kind = kind;
            s.dynamic = isDynamic;
            s.key = key;
            s.shape = shape;
            s.obj = rb;
            s.eid = bodyCfg.eid;

            shapes_.emplace(s.id, std::move(s));
            objToId_[rb] = s.id;
            chunkIndex_.emplace(chunk_key_hash(key.cx, key.cy), s.id);

            return { s.id, kind, isDynamic, bodyCfg.eid };
        }

    private:
        RF::RiftState& state_;
        RFPhys::World& phys_;

        ShapeId nextId_;
        std::unordered_map<ShapeId, Stored> shapes_;
        std::unordered_map<const btCollisionObject*, ShapeId> objToId_;
        std::unordered_multimap<int64_t, ShapeId> chunkIndex_;
    };

    // ===== Factory =====
    std::unique_ptr<IRiftWorld> Create(RF::RiftState& state, RFPhys::World& phys) {
        return std::make_unique<WorldImpl>(state, phys);
    }

} // namespace RiftWorld
