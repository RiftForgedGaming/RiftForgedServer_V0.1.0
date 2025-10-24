// BasicAttack.hpp — Basic melee attack ability
#pragma once
#include <cstdint>
#include "RiftState.hpp"                          // RF::RiftState, RF::Transform, RF::EntityID
#include "RiftPhys/RiftPhysAPI.hpp"               // RFPhys::World
#include "src/core/common_types/common_types.hpp" // ::RiftHandler::Shared::Vec3

namespace RiftAbilities::Player::Combat::BasicAttack {

    struct ExecuteContext {
        RF::RiftState& state;
        RFPhys::World& phys;
        RF::EntityID   instigator;

        ::RiftHandler::Shared::Vec3 origin;   // ray start
        ::RiftHandler::Shared::Vec3 dir;      // ray direction (any length; normalized internally)

        float range{ 2.5f };
        float damage{ 10.0f }; // TODO: integrate real damage application
        float impulse{ 2.0f };  // physics impact impulse along dir
        bool  ignoreSelf{ true };
    };

    struct Result {
        bool hit{ false };
        uint32_t target_eid{ 0 };
        ::RiftHandler::Shared::Vec3 hit_point{ 0,0,0 };
        ::RiftHandler::Shared::Vec3 hit_normal{ 0,0,1 };
    };

    Result Execute(const ExecuteContext& ctx);

} // namespace RiftAbilities::Player::Combat::BasicAttack
