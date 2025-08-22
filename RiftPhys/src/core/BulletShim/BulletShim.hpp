#pragma once
#include "../../../include/RiftPhys/IRiftPhysics.hpp"

// Adjust this include path to your exported/public header for RiftState.
#include "../../../RiftState/include/RiftState/RiftState.hpp"

#include <unordered_map>
#include <cstdint>

namespace RFPhysShim {

    class BulletShim {
    public:
        explicit BulletShim(RiftPhys::IRiftPhysics& phys, bool topDown = true)
            : phys_(phys), topDown_(topDown) {
        }

        // Spawn/destroy a physics proxy for a game entity
        void on_spawn(uint32_t id, const RF::Transform& t);
        void on_destroy(uint32_t id);

        // Very simple input → velocity (kept from your top-down example)
        void apply_input(uint32_t id, float mx, float my);

        // Step physics and push transforms back into RiftState
        void step(float dt, RF::RiftState& state);

    private:
        RiftPhys::IRiftPhysics& phys_;
        bool topDown_{ true };

        // Map game entity -> physics object id
        std::unordered_map<uint32_t, uint32_t> eid2phys_;
    };

} // namespace RFPhysShim
