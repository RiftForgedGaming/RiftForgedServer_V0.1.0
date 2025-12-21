// File: RiftCalcs/include/CombatCalcs/CombatCalcs.hpp
#pragma once

#include "include/RiftShared/Ids.hpp"       // RF::EntityID, AbilityID, etc.
#include "include/RiftShared/Math.hpp"      // RF::Vec3
#include "include/RiftState/RiftState.hpp"  // RF::RiftState

#include "include/RiftAbilitiesGate/AbilityRuntime.hpp" // Pack, ExecCtx, Hooks, StatusResolver

namespace rshard {
    struct ShardWorld; // matches declaration in ShardWorld.hpp (class)
}

namespace RF::Calcs::Combat {

    // Top-level combat entry point for executing an ability.
    //
    // - state : authoritative game state (transforms, stats, statuses, etc.)
    // - shard : ShardWorld (AOI, world raycasts, tile worlds)
    // - pack  : loaded ability pack (definitions)
    // - ctx   : per-cast context (caster, abilityId, tick, aim data, etc.)
    //
    // Returns:
    //   true  if an ability with ctx.abilityId was found and executed.
    //   false if the ability id is unknown.
    bool ExecuteAbility(
        RF::RiftState& state,
        rshard::ShardWorld& shard,
        const RiftAbilitiesRuntime::Pack& pack,
        const RiftAbilitiesRuntime::ExecCtx& ctx,
        const RiftAbilitiesRuntime::StatusResolver& SR
    );

    bool ApplyDamage(
        RF::RiftState& state,
        EntityID            src,
        EntityID            tgt,
        const RF::DamageSpec& spec
    );

    void TickStatuses(RF::RiftState& state, float dtSec);

} // namespace RF::Calcs::Combat
    