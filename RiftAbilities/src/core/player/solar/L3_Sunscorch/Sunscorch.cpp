//#include "pch.h"
//#include "Sunscorch.hpp"
//#include <btBulletDynamicsCommon.h>
//#include <cmath>
//
//namespace {
//    static btDynamicsWorld* get_world(RFPhys::World& w) { return w.raw(); }
//
//    // find EID for a Bullet object via userIndex (your server sets it on spawn)
//    static uint32_t eid_from(const btCollisionObject* co) {
//        if (!co) return 0u;
//        return static_cast<uint32_t>(co->getUserIndex());
//    }
//} // anon
//
//namespace RiftAbilities::Player::Solar::L3_Sunscorch {
//
//    Result Execute(ExecuteContext& ctx) {
//        Result out{};
//        auto* world = get_world(ctx.phys);
//        if (!world) return out;
//
//        RF::Transform ct{};
//        if (!ctx.state.get_transform(ctx.caster, ct)) return out;
//
//        // Z-up: forward vector from yaw (XY plane)
//        const float dirx = std::sin(ct.yaw);
//        const float diry = std::cos(ct.yaw);
//        const float dirz = 0.0f;
//
//        // Ray start slightly above feet; end at max range
//        const btVector3 from(ct.px, ct.py, ct.pz + 0.6f);
//        const btVector3 to(ct.px + dirx * ctx.range,
//            ct.py + diry * ctx.range,
//            ct.pz + 0.6f + dirz * ctx.range);
//
//        btCollisionWorld::ClosestRayResultCallback cb(from, to);
//        world->rayTest(from, to, cb);
//
//        if (!cb.hasHit()) return out;
//
//        const btCollisionObject* hitObj = cb.m_collisionObject;
//        uint32_t hitEid = eid_from(hitObj);
//        if (ctx.selfImmunity && hitEid == ctx.caster.v) {
//            // If we hit ourselves (shouldn’t happen often), treat as miss.
//            return out;
//        }
//
//        // Knockback along lance direction (constant speed for a brief shove)
//        if (btRigidBody* rb = btRigidBody::upcast(const_cast<btCollisionObject*>(hitObj))) {
//            rb->setLinearVelocity(btVector3(dirx * ctx.knockbackSpeed,
//                diry * ctx.knockbackSpeed,
//                0.0f));
//            rb->activate(true);
//        }
//
//        const btVector3 hp = cb.m_hitPointWorld;
//        out.hit = true;
//        out.hitEntity = hitEid;
//        out.hx = hp.x(); out.hy = hp.y(); out.hz = hp.z();
//        return out;
//    }
//
//} // namespace RiftAbilities::Player::Solar::L3_Sunscorch
