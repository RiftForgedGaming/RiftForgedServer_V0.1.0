#include "pch.h"
#include "BulletShim.hpp"

using namespace RFPhysShim;

void BulletShim::on_spawn(uint32_t id, const RFS::Transform& t)
{
    RiftPhys::RigidBodyDesc rb{}; rb.dynamic = true; rb.mass = 1.f; rb.shape = { RiftPhys::ShapeKind::Sphere, 0.5f, 0, 0 };
    RiftPhys::Pose p{ t.px, t.py, t.pz, t.yaw };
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
    const float speed = 4.0f; // tune
    phys_.set_velocity(it->second, mx * speed, 0.f, my * speed); // top-down: XZ plane
}

void BulletShim::step(float dt, RFS::State& state)
{
    phys_.step(dt);
    // Readback Bullet poses -> RFS::State
    for (auto it = eid2phys_.begin(); it != eid2phys_.end(); ++it) {
        const uint32_t eid = it->first;
        RiftPhys::Pose p{};
        if (phys_.get_pose(it->second, p)) {
            RFS::Transform t{}; RFS::Anim a{};
            if (state.try_get(eid, &t, &a)) {
                t.px = p.px; t.py = p.py; t.pz = p.pz; t.yaw = p.yaw;
                state.set_transform(eid, t);
                state.set_anim(eid, a);
            }
        }
    }
}