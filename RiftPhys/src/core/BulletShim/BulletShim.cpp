#include "pch.h"
#include "BulletShim.hpp"
#include <cmath>
#include <algorithm>

using namespace RFPhysShim;
using namespace RiftPhys;

static inline float clampf(float x, float a, float b) { return (x < a) ? a : (x > b) ? b : x; }

inline Pose BulletShim::ToPose(const RF::Transform& t) {
    // We’ll store player yaw in Pose.yaw; roll/pitch handled by camera, not physics
    return Pose{ t.px, t.py, t.pz, t.yaw };
}
inline void BulletShim::FromPose(const Pose& p, RF::Transform& t) {
    t.px = p.px; t.py = p.py; t.pz = p.pz; t.yaw = p.yaw;
}

void BulletShim::on_spawn(uint32_t id, const RF::Transform& t)
{
    RigidBodyDesc rb{};
    rb.dynamic = false;             // massless for kinematic
    rb.mass = 0.0f;
    rb.kinematic = useKinematic_;
    rb.ccd = false;             // character uses sweeps; keep CCD for bullets/projectiles
    rb.shape.kind = ShapeKind::Capsule;
    rb.shape.x = cfg_.radius;       // radius
    rb.shape.y = cfg_.height;       // cylinder height
    rb.shape.mat = { 0.0f, 0.0f };    // friction at controller level; keep 0 to avoid odd Bullet friction impulses

    const uint32_t pid = phys_.create_body(rb, ToPose(t));
    eid2phys_[id] = pid;
    move_[id] = Motion{};
}

void BulletShim::on_destroy(uint32_t id)
{
    auto it = eid2phys_.find(id); if (it == eid2phys_.end()) return;
    phys_.destroy(it->second);
    eid2phys_.erase(it);
    move_.erase(id);
}

void BulletShim::apply_input(uint32_t id, float inputX, float inputY, bool jumpRequested, float cameraYaw)
{
    // Stash desired input for this frame by overloading Motion's grounded flag? Better: we simulate in step().
    // We’ll keep inputs by writing into a small temp map or call simulate_character directly from your game loop.
    // Here we’ll just use step() to run per-entity with cached inputs—keep it simple:
    // To keep code compact, we call simulate_character from step()—so store inputs transiently in a side map if you prefer.
    // For now, call simulate_character immediately with dt=0; real motion happens in step() with actual dt.
    (void)id; (void)inputX; (void)inputY; (void)jumpRequested; (void)cameraYaw;
    // Intentionally no-op; pipe your inputs to simulate_character in your game loop or extend this shim to store them.
}

static inline void rotate2D(float yaw, float x, float y, float& ox, float& oy) {
    const float c = std::cos(yaw), s = std::sin(yaw);
    ox = c * x - s * y;
    oy = s * x + c * y;
}

void BulletShim::simulate_character(uint32_t id, float dt, float inX, float inY, bool jump, float camYaw)
{
    auto itBody = eid2phys_.find(id); if (itBody == eid2phys_.end()) return;
    const uint32_t pid = itBody->second;

    Pose cur{};
    if (!phys_.get_pose(pid, cur)) return;

    Motion& m = move_[id];

    // 1) Build desired horizontal delta (camera yaw rotates input into world XY)
    float wishX = 0.f, wishY = 0.f;
    rotate2D(camYaw, inX, inY, wishX, wishY);
    const float wishLen = std::sqrt(wishX * wishX + wishY * wishY);
    if (wishLen > 1e-5f) { wishX /= wishLen; wishY /= wishLen; }
    float dx = wishX * cfg_.speed * dt;
    float dy = wishY * cfg_.speed * dt;

    // 2) Gravity & jump (Z axis)
    if (m.grounded && jump) {
        m.vZ = cfg_.jumpSpeed;
        m.grounded = false;
    }
    else {
        m.vZ -= cfg_.gravity * dt;
    }
    float dz = m.vZ * dt;

    // 3) Main sweep/slide loop
    Pose p = cur;
    const float NdotUpMin = std::cos(cfg_.maxSlopeDeg * 3.14159265f / 180.f); // up·normal threshold
    float remX = dx, remY = dy, remZ = dz;

    for (int iter = 0; iter < cfg_.maxIters; ++iter) {
        Pose to = p; to.px += remX; to.py += remY; to.pz += remZ;

        SweepHit hit{};
        const bool collided = phys_.sweep_capsule(cfg_.radius, cfg_.height, p, to, /*ignoreEid=*/id, hit);
        if (!collided) {
            p = to; // full move
            break;
        }

        // Advance to just before impact
        const float t = clampf(hit.t - 1e-3f, 0.f, 1.f);
        p.px += remX * t;
        p.py += remY * t;
        p.pz += remZ * t;

        // Slide remaining vector along the plane
        const float nx = hit.nx, ny = hit.ny, nz = hit.nz;
        const float dot = remX * nx + remY * ny + remZ * nz;
        remX -= dot * nx; remY -= dot * ny; remZ -= dot * nz;

        // If the surface is floor-like and we were moving down, zero vertical velocity when hitting it
        if (nz > NdotUpMin && m.vZ < 0.0f) {
            m.vZ = 0.0f;
        }

        // Tiny remainder kill
        const float mag2 = remX * remX + remY * remY + remZ * remZ;
        if (mag2 < 1e-6f) break;
    }

    // 4) Ground snap probe (makes small stairs/bumps sticky and sets grounded flag)
    m.grounded = false;
    {
        Pose downTo = p; downTo.pz -= cfg_.groundSnap;
        SweepHit g{};
        if (phys_.sweep_capsule(cfg_.radius, cfg_.height, p, downTo, /*ignoreEid=*/id, g)) {
            // Check slope
            if (g.nz > NdotUpMin) {
                // Snap to just above ground
                const float snap = (cfg_.groundSnap * g.t) + cfg_.skin;
                p.pz -= snap;
                m.grounded = true;
                if (m.vZ < 0.0f) m.vZ = 0.0f; // kill residual fall
            }
        }
    }

    // 5) Commit pose (kinematic set)
    phys_.set_pose_kinematic(pid, p);
}

void BulletShim::step(float dt, RF::RiftState& state)
{
    // Your physics world step (bodies, projectiles, etc.)
    phys_.step(dt);

    // Pull transforms and simulate controllers
    for (auto it = eid2phys_.begin(); it != eid2phys_.end(); ++it) {
        const uint32_t eid = it->first;
        RF::EntityID ent{ eid };
        if (!state.is_alive(ent)) continue;

        // Get current transform (for yaw & network auth; Pose read happens inside simulate)
        RF::Transform t{};
        if (!state.get_transform(ent, t)) continue;

        // Hook in your input system here. For demo, we assume you’ve cached per-entity inputs somewhere.
        // Example placeholders:
        const float inputX = 0.0f;              // [-1,1] strafe
        const float inputY = 0.0f;              // [-1,1] forward
        const bool  jump = false;
        const float camYaw = t.yaw;             // use player yaw; or pass camera yaw if separate

        simulate_character(eid, dt, inputX, inputY, jump, camYaw);

        // Write back final transform for render/sim (Pose already set into Bullet; mirror to state)
        Pose p{}; if (phys_.get_pose(it->second, p)) {
            FromPose(p, t);
            state.set_transform(ent, t);
        }
    }
}
