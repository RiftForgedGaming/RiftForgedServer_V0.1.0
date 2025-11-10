#pragma once
#include "include/RiftState/RiftState.hpp"
#include "include/RiftPhys/RiftPhysAPI.hpp"

namespace RiftAbilities::Player::Solar::SolarBurst {

    struct ExecuteContext {
        RF::RiftState& state;
        RFPhys::World& phys;
        RF::EntityID     caster;
        float            radius{ 3.0f };         // meters (XY plane, Z-up)
        float            knockbackSpeed{ 6.0f }; // m/s applied as linear velocity
        bool             selfImmunity{ true };   // don't affect the caster
    };

    struct Result {
        unsigned affectedCount{ 0 };
    };

    Result Execute(ExecuteContext& ctx);

} // namespace RiftAbilities::Player::Solar::L1_Solar_Burst
