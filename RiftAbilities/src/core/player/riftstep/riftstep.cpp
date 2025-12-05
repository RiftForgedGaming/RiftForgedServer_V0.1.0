//#include "pch.h"
//#include "riftstep.hpp"
//#include <btBulletDynamicsCommon.h>
//#include <algorithm>
//#include <cmath>
//
//namespace {
//    static btRigidBody* find_rb_by_eid(RiftPhysRust::World& world, uint32_t eid) {
//        auto* w = world.raw(); if (!w) return nullptr;
//        auto& arr = w->getCollisionObjectArray();
//        for (int i = 0, n = arr.size(); i < n; ++i) {
//            if (auto* rb = btRigidBody::upcast(arr[i])) {
//                if ((uint32_t)rb->getUserIndex() == eid) return rb;
//            }
//        }
//        return nullptr;
//    }
//
//    // Ray that ignores the player’s own rigid body
//    struct IgnoreSelfRay : btCollisionWorld::ClosestRayResultCallback {
//        int ignoreUserIndex;
//        IgnoreSelfRay(const btVector3& from, const btVector3& to, int ignore)
//            : btCollisionWorld::ClosestRayResultCallback(from, to), ignoreUserIndex(ignore) {
//            m_collisionFilterGroup = btBroadphaseProxy::DefaultFilter;
//            m_collisionFilterMask = btBroadphaseProxy::AllFilter; // collide with everything
//        }
//        btScalar addSingleResult(btCollisionWorld::LocalRayResult& rayResult,
//            bool normalInWorldSpace) override {
//            if (rayResult.m_collisionObject &&
//                rayResult.m_collisionObject->getUserIndex() == ignoreUserIndex)
//                return 1.0f; // skip self
//            return ClosestRayResultCallback::addSingleResult(rayResult, normalInWorldSpace);
//        }
//    };
//} // anon
//
//namespace RiftAbilities::Player::Riftstep {
//
//    Result Execute(ExecuteContext& ctx) {
//        Result out{};
//
//        // ---- Current pose
//        RF::Transform t{};
//        if (!ctx.state.get_transform(ctx.eid, t)) return out;
//
//        // ---- Direction (planar, Z-up)
//        float dx = ctx.dir.x, dy = ctx.dir.y;
//        const float len = std::sqrt(dx * dx + dy * dy);
//        if (len > 1e-6f) { dx /= len; dy /= len; }
//        else { dx = 0.f; dy = 1.f; } // default +Y
//
//        // Desired travel endpoints (no sweep/raycast yet)
//        out.from = { t.px, t.py, t.pz };
//        out.to = { t.px + dx * ctx.maxRange, t.py + dy * ctx.maxRange, t.pz };
//
//        // ---- Constants for traversal feel
//        constexpr float kHoverZ = 0.25f;  // sweep slightly above ground
//        constexpr float kBackoffSweep = 0.02f;  // stop just before sweep impact
//        constexpr float kBackoffRay = 0.03f;  // stop just before wall hit
//        constexpr float kRayZ = 0.60f;  // mid/eye-ish ray height
//
//        // ---- HALF capsule for traversal (less snagging)
//        const float sweepRadius = ctx.radius * 0.5f;
//        const float sweepCylHeight = ctx.height * 0.5f;
//
//        // 1) Capsule sweep (½ size, with hover)
//        RFPhys::CapsuleSweepQuery q{};
//        q.radius = sweepRadius;
//        q.height = sweepCylHeight;
//        q.fromPos = { out.from.x, out.from.y, out.from.z + kHoverZ };
//        q.toPos = { out.to.x,   out.to.y,   out.to.z + kHoverZ };
//        q.rot = { 0,0,0,1 };
//        q.group = 0x0001;
//        q.mask = 0xFFFF;
//        q.ignoreEntity = ctx.eid.v;
//        q.allowedPenetration = std::max(0.01f, ctx.allowedPen);
//
//        RFPhys::SweepHit sweep = ctx.phys.capsuleSweep(q);
//
//        // 2) Raycast guard (at kRayZ) to catch tall walls/terrain faces
//        float rayFrac = 1.0f;
//        if (btDynamicsWorld* w = ctx.phys.raw()) {
//            btRigidBody* self = find_rb_by_eid(ctx.phys, ctx.eid.v);
//            const int ignoreIdx = self ? self->getUserIndex() : (int)ctx.eid.v;
//
//            const btVector3 rFrom(out.from.x, out.from.y, out.from.z + kRayZ);
//            const btVector3 rTo(out.to.x, out.to.y, out.to.z + kRayZ);
//
//            IgnoreSelfRay rc(rFrom, rTo, ignoreIdx);
//            w->rayTest(rFrom, rTo, rc);
//            if (rc.hasHit()) {
//                rayFrac = std::clamp((float)rc.m_closestHitFraction - kBackoffRay, 0.0f, 1.0f);
//            }
//        }
//
//        // 3) Pick earliest stop between sweep and ray
//        float finalFrac = 1.0f;
//        if (sweep.hit) finalFrac = std::min(finalFrac, std::clamp(sweep.fraction - kBackoffSweep, 0.0f, 1.0f));
//        finalFrac = std::min(finalFrac, rayFrac);
//
//        // Resolve final pos (keep original Z; hover/ray Z were only for collision query)
//        RFPhys::float3 finalP = {
//            out.from.x + (out.to.x - out.from.x) * finalFrac,
//            out.from.y + (out.to.y - out.from.y) * finalFrac,
//            out.from.z
//        };
//
//        out.hit = sweep.hit || (finalFrac < 0.999f);
//        out.fraction = finalFrac;
//        out.final = finalP;
//
//        // ---- Teleport Bullet body
//        if (auto* rb = find_rb_by_eid(ctx.phys, ctx.eid.v)) {
//            btTransform bt; bt.setIdentity();
//            bt.setOrigin(btVector3(finalP.x, finalP.y, finalP.z));
//            rb->setWorldTransform(bt);
//            rb->setInterpolationWorldTransform(bt);
//            rb->setLinearVelocity(btVector3(0, 0, 0)); // snappy
//            rb->activate(true);
//        }
//
//        // ---- Update authoritative state
//        t.px = finalP.x; t.py = finalP.y; t.pz = finalP.z;
//        ctx.state.set_transform(ctx.eid, t);
//
//        return out;
//    }
//
//} // namespace RiftAbilities::Player::Riftstep
