#pragma once
#include "include/RiftState/RiftState.hpp"
#include "include/RiftPhys/RiftPhysAPI.hpp"

namespace RiftAbilities::Player::Solar::L3_Sunscorch {

    struct ExecuteContext {
        RF::RiftState& state;
        RFPhys::World& phys;
        RF::EntityID   caster;

        float range{ 10.0f };          // meters
        float knockbackSpeed{ 8.0f };  // m/s to apply along lance direction
        bool  selfImmunity{ true };    // ignore caster
    };

    struct Result {
        bool  hit{ false };
        uint32_t hitEntity{ 0 };
        float hx{ 0 }, hy{ 0 }, hz{ 0 };   // world hit point
    };

    Result Execute(ExecuteContext& ctx);

} // namespace RiftAbilities::Player::Solar::L3_Sunscorch
