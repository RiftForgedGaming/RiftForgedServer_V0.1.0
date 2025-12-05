//#include "pch.h"
//#include "SolarBurst.hpp"
//#include "include/RiftShared/PhysicsWorld.hpp"
//#include <cmath>
//#include <algorithm>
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
//} // anon
//
//namespace RiftAbilities::Player::Solar::SolarBurst {
//
//    Result Execute(ExecuteContext& ctx) {
//        Result out{};
//
//        RF::Transform casterT{};
//        if (!ctx.state.get_transform(ctx.caster, casterT)) return out;
//
//        const float cx = casterT.px, cy = casterT.py;
//        const float R = std::max(0.0f, ctx.radius);
//        const float R2 = R * R;
//
//        // Iterate entities in state — affect anything within radius on XY plane
//        ctx.state.for_each_entity([&](RF::EntityID e) {
//            if (ctx.selfImmunity && e.v == ctx.caster.v) return;
//
//            RF::Transform t{};
//            if (!ctx.state.get_transform(e, t)) return;
//
//            const float dx = t.px - cx;
//            const float dy = t.py - cy;
//            const float d2 = dx * dx + dy * dy;
//            if (d2 > R2) return;
//
//            // direction from center → outward
//            float nx = dx, ny = dy;
//            float len = std::sqrt(std::max(1e-8f, d2));
//            nx /= len; ny /= len;
//
//            // Apply knockback as a one-frame velocity impulse
//            if (auto* rb = find_rb_by_eid(ctx.phys, e.v)) {
//                rb->setLinearVelocity(btVector3(nx * ctx.knockbackSpeed,
//                    ny * ctx.knockbackSpeed,
//                    0.0f));
//                rb->activate(true);
//            }
//            else {
//                // Fallback: nudge transform directly if no body (rare)
//                t.px += nx * 0.10f;
//                t.py += ny * 0.10f;
//                ctx.state.set_transform(e, t);
//            }
//            ++out.affectedCount;
//            });
//
//        return out;
//    }
//
//} // namespace RiftAbilities::Player::Solar::L1_Solar_Burst
