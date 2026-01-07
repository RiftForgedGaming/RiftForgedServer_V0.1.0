// RiftGameSim/include/RiftGameSim/AbilityHooks.hpp

#pragma once

#include "include/RiftAbilitiesGate/Hooks.hpp"
#include "include/RiftShared/StableId.hpp"

namespace RF { class RiftState; }
namespace RF::World { class RiftWorld; }

namespace RF::GameSim {

    RiftAbilities::Hooks BuildAbilityHooks(
        RF::RiftState& state,
        RF::World::RiftWorld& world
    );

} // namespace RF::GameSim
