#include "pch.h"
#include "BulletShim.hpp"

using namespace RFPhysShim;

static inline RiftPhys::Pose ToPose(const RF::Transform& t) {
    // Assumes RF::Transform fields: px, py, pz, yaw (Z-up yaw).
    // If your names differ, update here.
    return RiftPhys::Pose{ t.px, t.py, t.pz, t.yaw };
}

static inline void FromPose(const RiftPhys::Pose& p, RF::Transform& t) {
    t.px = p.px;
    t.py = p.py;
    t.pz = p.pz;
    t.yaw = p.yaw;
}

void BulletShim::on_spawn(uint32_t id, const RF::Transform& t)
{
    // For now: sphere proxy (swap to capsule when ready)
    RiftPhys::RigidBodyDesc rb{};
    rb.dynamic = true;
    rb.mass = 1.f;
    rb.kinematic = false;
    rb.ccd = true;

    // Sphere: x = radius
    rb.shape = { RiftPhys::ShapeKind::Sphere, 0.5f, 0.0f, 0.0f };

    RiftPhys::Pose p = ToPose(t);
    const uint32_t pid = phys_.create_body(rb, p);
    eid2phys_[id] = pid;
}

void BulletShim::on_destroy(uint32_t id)
{
    auto it = eid2phys_.find(id); if (it == eid2phys_.end()) return;
    phys_.destroy(it->second);
    eid2phys_.erase(it);
}

void BulletShim::apply_input(uint32_t id, float mx, float my)
{
    auto it = eid2phys_.find(id); if (it == eid2phys_.end()) return;

    // Top-down: XZ plane movement; if your world uses XY for ground, flip mapping.
    const float speed = 4.0f;
    if (topDown_) {
        phys_.set_velocity(it->second, mx * speed, 0.f, my * speed);  // XZ
    }
    else {
        phys_.set_velocity(it->second, mx * speed, my * speed, 0.f);  // XY
    }
}

void BulletShim::step(float dt, RF::RiftState& state)
{
    phys_.step(dt);

    // Push physics transforms back into RiftState
    for (auto it = eid2phys_.begin(); it != eid2phys_.end(); ++it) {
        const uint32_t eid_u32 = it->first;
        const uint32_t pid = it->second;

        // If you need a strong EntityID, add a small helper constructor/cast
        // e.g., RF::EntityID eid{eid_u32}; (adjust if your EntityID differs)
        RF::EntityID eid{ eid_u32 };

        if (!state.is_alive(eid)) {
            // Entity no longer exists—tear down the physics object
            phys_.destroy(pid);
            // careful: do not invalidate iterator; mark for removal
            continue;
        }

        RiftPhys::Pose p{};
        if (!phys_.get_pose(pid, p)) continue;

        RF::Transform t{};
        if (state.get_transform(eid, t)) {
            FromPose(p, t);
            state.set_transform(eid, t);
        }
    }

    // Clean up any dead entities in the map (second pass to avoid iterator invalidation)
    for (auto it = eid2phys_.begin(); it != eid2phys_.end(); ) {
        RF::EntityID eid{ it->first };
        if (!state.is_alive(eid)) {
            phys_.destroy(it->second);
            it = eid2phys_.erase(it);
        }
        else {
            ++it;
        }
    }
}
