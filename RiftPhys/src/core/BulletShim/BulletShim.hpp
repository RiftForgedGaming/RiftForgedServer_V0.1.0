#pragma once

#include "../../../include/RiftPhys/IRiftPhysics.hpp"
#include "../../../RiftState/include/RiftState/RiftState.hpp"  // adjust path if needed

#include <unordered_map>
#include <cstdint>

namespace RFPhysShim {

    // 3D character controller config (tweak in game)
    struct CC3DConfig {
        float radius = 0.40f;   // capsule radius
        float height = 1.20f;   // cylinder height (no hemispheres)
        float speed = 6.00f;   // horizontal m/s
        float gravity = 9.81f;   // m/s^2
        float jumpSpeed = 5.50f;   // initial jump velocity (m/s)
        float maxSlopeDeg = 52.0f;   // walkable slope limit
        float groundSnap = 0.20f;   // snap distance each frame
        int   maxIters = 3;       // sweep/slide iterations
        float skin = 0.005f;  // shell to stay off surfaces
    };

    class BulletShim {
    public:
        explicit BulletShim(RiftPhys::IRiftPhysics& phys,
            const CC3DConfig& cfg = {},
            bool enableKinematicCapsules = true)
            : phys_(phys), cfg_(cfg), useKinematic_(enableKinematicCapsules) {
        }

        // Spawns a kinematic capsule controller for an RF entity
        void on_spawn(uint32_t id, const RF::Transform& t);

        void on_destroy(uint32_t id);

        // Frame controls (camera yaw in radians; input is local-space WASD in [-1..1])
        void apply_input(uint32_t id, float inputX, float inputY, bool jumpRequested, float cameraYaw);

        // Step physics and write back transforms to RiftState
        void step(float dt, RF::RiftState& state);

    private:
        struct Motion {
            float vZ = 0.0f;
            bool  grounded = false;
        };

        RiftPhys::IRiftPhysics& phys_;
        CC3DConfig cfg_;
        bool useKinematic_{ true };

        std::unordered_map<uint32_t, uint32_t> eid2phys_; // entity -> physics id
        std::unordered_map<uint32_t, Motion>   move_;     // entity -> motion state

        // Helpers
        static inline RiftPhys::Pose ToPose(const RF::Transform& t);
        static inline void FromPose(const RiftPhys::Pose& p, RF::Transform& t);

        // One-frame move/slide solve using sweeps
        void simulate_character(uint32_t id, float dt, float wishX, float wishY, bool jump, float camYaw);
    };

} // namespace RFPhysShim
