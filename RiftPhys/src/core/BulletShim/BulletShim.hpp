#pragma once

#include <unordered_map>
#include <cstdint>
#include "../../../include/RiftPhys/IRiftPhysics.hpp"
#include "../BulletAdapter/BulletAdapter.hpp"              // local, non-API
#include "RiftState.hpp"                 // for RFS::State, RFS::Transform

namespace RFPhysShim {

    class BulletShim final {
    public:
        explicit BulletShim(bool topDown = true) : phys_(topDown) {}

        void init_world() { phys_.init(); }
        void on_spawn(uint32_t id, const RFS::Transform& t);
        void on_destroy(uint32_t id);
        void apply_input(uint32_t id, float mx, float my);
        void step(float dt, RFS::State& state);

    private:
        RiftPhys::BulletAdapter phys_;
        std::unordered_map<uint32_t, uint32_t> eid2phys_;
    };

} // namespace RFPhysShim