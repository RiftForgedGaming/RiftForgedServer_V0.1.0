#pragma once
#include "include/RiftState/RiftState.hpp"
#include "include/RiftPhys/RiftPhysAPI.hpp"
#include "src/core/common_types/common_types.hpp" // ::RiftHandler::Shared::Vec3

namespace RiftAbilities::Player::Riftstep {

    struct ExecuteContext {
        RF::RiftState& state;
        RFPhys::World& phys;
        RF::EntityID                           eid;
        ::RiftHandler::Shared::Vec3            dir;        // world dir; normalized or zero
        float                                  maxRange{ 6.0f };
        float                                  radius{ 0.45f };
        float                                  height{ 1.0f };
        float                                  allowedPen{ 0.02f };
    };

    struct Result {
        RFPhys::float3 from{};
        RFPhys::float3 to{};
        RFPhys::float3 final{};
        bool           hit{ false };
        float          fraction{ 1.0f };
    };

    Result Execute(ExecuteContext& ctx);

} // namespace RiftAbilities::Player::Riftstep
