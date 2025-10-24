// BasicAttack.cpp
#include "pch.h"
#include "basicattack.hpp"
#include <btBulletDynamicsCommon.h>
#include <cmath>
#include <algorithm>

namespace {

    static inline ::RiftHandler::Shared::Vec3 norm_or_fwd_if_zero(
        const ::RiftHandler::Shared::Vec3& d,
        const RF::Transform& t)
    {
        const float len2 = d.x * d.x + d.y * d.y + d.z * d.z;
        if (len2 < 1e-8f) {
            // Fallback to forward from yaw (Z-up)
            return { std::sin(t.yaw), std::cos(t.yaw), 0.0f };
        }
        const float inv = 1.0f / std::sqrt((std::max)(1e-8f, len2));
        return { d.x * inv, d.y * inv, d.z * inv };
    }

    static inline btDiscreteDynamicsWorld* raw_world(RFPhys::World& w) {
        // Matches usage pattern seen in SolarBurst (world.raw()->getCollisionObjectArray())
        return static_cast<btDiscreteDynamicsWorld*>(w.raw());
    }

    static btRigidBody* rb_from_obj(const btCollisionObject* obj) {
        return obj ? btRigidBody::upcast(const_cast<btCollisionObject*>(obj)) : nullptr;
    }

} // anon

namespace RiftAbilities::Player::Combat::BasicAttack {

    Result Execute(const ExecuteContext& ctx) {
        Result out{};

        // Grab instigator transform for dir fallback
        RF::Transform instT{};
        if (!ctx.state.get_transform(ctx.instigator, instT)) {
            return out;
        }

        auto* w = raw_world(ctx.phys);
        if (!w) return out;

        const auto dirN = norm_or_fwd_if_zero(ctx.dir, instT);
        const btVector3 from(ctx.origin.x, ctx.origin.y, ctx.origin.z);
        const btVector3 to = from + btVector3(dirN.x, dirN.y, dirN.z) * ctx.range;

        // Collect all hits, then choose the closest valid (not self, dynamic body etc.)
        btCollisionWorld::AllHitsRayResultCallback cb(from, to);
        w->rayTest(from, to, cb);

        if (!cb.hasHit()) return out;

        int best = -1;
        btScalar bestFrac = 1e9f;

        const int n = cb.m_collisionObjects.size();
        for (int i = 0; i < n; ++i) {
            const btCollisionObject* obj = cb.m_collisionObjects[i];
            btRigidBody* rb = rb_from_obj(obj);
            if (!rb) continue;

            const uint32_t eid = static_cast<uint32_t>(rb->getUserIndex());

            if (ctx.ignoreSelf && eid == ctx.instigator.v) continue;
            if (rb->isStaticOrKinematicObject()) continue; // only hit dynamic actors

            const btScalar f = cb.m_hitFractions[i];
            if (f < bestFrac) { bestFrac = f; best = i; }
        }

        if (best < 0) {
            // We hit something, but nothing valid (likely self/terrain). Treat as miss.
            return out;
        }

        // Fill result
        const btVector3 hp = cb.m_hitPointWorld[best];
        const btVector3 hn = cb.m_hitNormalWorld[best];
        const btCollisionObject* obj = cb.m_collisionObjects[best];
        btRigidBody* rb = rb_from_obj(obj);

        out.hit = true;
        out.target_eid = static_cast<uint32_t>(rb->getUserIndex());
        out.hit_point = { (float)hp.x(), (float)hp.y(), (float)hp.z() };
        out.hit_normal = { (float)hn.x(), (float)hn.y(), (float)hn.z() };

        // Apply a small impulse along shot direction
        if (ctx.impulse > 0.0f) {
            rb->activate(true);
            rb->applyCentralImpulse(btVector3(dirN.x, dirN.y, dirN.z) * ctx.impulse);
        }

        // TODO(brinn): integrate real damage application against RF::State and/or emit
        // a definitive S2C (e.g., S2C_CombatEvent) here if you want immediate client feedback.

        return out;
    }

} // namespace RiftAbilities::Player::Combat::BasicAttack
