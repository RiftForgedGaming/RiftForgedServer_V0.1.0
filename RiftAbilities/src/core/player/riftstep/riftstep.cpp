#include "pch.h"
#include "riftstep.hpp"
#include <btBulletDynamicsCommon.h>
#include <algorithm>
#include <cmath>

namespace {
    static btRigidBody* find_rb_by_eid(RFPhys::World& world, uint32_t eid) {
        auto* w = world.raw(); if (!w) return nullptr;
        auto& arr = w->getCollisionObjectArray();
        for (int i = 0, n = arr.size(); i < n; ++i) {
            if (auto* rb = btRigidBody::upcast(arr[i])) {
                if ((uint32_t)rb->getUserIndex() == eid) return rb;
            }
        }
        return nullptr;
    }
} // anon

namespace RiftAbilities::Player::Riftstep {

    Result Execute(ExecuteContext& ctx) {
        Result out{};

        // current pose
        RF::Transform t{};
        if (!ctx.state.get_transform(ctx.eid, t)) return out;

        // planar normalize (Z-up)
        float dx = ctx.dir.x, dy = ctx.dir.y;
        const float len = std::sqrt(dx * dx + dy * dy);
        if (len > 1e-6f) { dx /= len; dy /= len; }
        else { dx = 0.f; dy = 1.f; } // default world +Y

        out.from = { t.px, t.py, t.pz };
        out.to = { t.px + dx * ctx.maxRange, t.py + dy * ctx.maxRange, t.pz };

        // high-level sweep via RFPhys
        RFPhys::CapsuleSweepQuery q{};
        q.radius = ctx.radius;
        q.height = ctx.height;
        q.fromPos = out.from;
        q.toPos = out.to;
        q.rot = { 0,0,0,1 };
        q.group = 0x0001;
        q.mask = 0xFFFF;
        q.ignoreEntity = ctx.eid.v;
        q.allowedPenetration = ctx.allowedPen;

        RFPhys::SweepHit hit = ctx.phys.capsuleSweep(q);
        out.hit = hit.hit;
        out.fraction = hit.fraction;

        RFPhys::float3 finalP = out.to;
        if (hit.hit) {
            const float f = std::clamp(hit.fraction - 0.01f, 0.0f, 1.0f);
            finalP = { t.px + dx * ctx.maxRange * f, t.py + dy * ctx.maxRange * f, t.pz };
        }
        out.final = finalP;

        // teleport Bullet body
        if (auto* rb = find_rb_by_eid(ctx.phys, ctx.eid.v)) {
            btTransform bt; bt.setIdentity();
            bt.setOrigin(btVector3(finalP.x, finalP.y, finalP.z));
            rb->setWorldTransform(bt);
            rb->setInterpolationWorldTransform(bt);
            rb->setLinearVelocity(btVector3(0, 0, 0));
            rb->activate(true);
        }

        // update authoritative state
        t.px = finalP.x; t.py = finalP.y; t.pz = finalP.z;
        ctx.state.set_transform(ctx.eid, t);

        return out;
    }

} // namespace RiftAbilities::Player::Riftstep
