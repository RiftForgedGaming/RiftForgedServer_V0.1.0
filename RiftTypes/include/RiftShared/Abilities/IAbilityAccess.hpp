// RiftTypes/include/RiftShared/Abilities/IAbilityAccess.hpp

#pragma once
#include <cstdint>
#include <string_view>
#include <span>

#include "include/RiftShared/Ids.hpp"

namespace RF {

    // Keep it small: returned every cast attempt.
    struct AbilityUsePolicy final {
        bool  unlocked = false;

        // Multipliers derived from ascension/mastery/etc.
        float will_cost_mul = 1.0f;
        float cooldown_rate_mul = 1.0f; // 1.2f means cooldown recovers 20% faster
        float damage_mul = 1.0f;
        float crit_bonus = 0.0f;
    };

    struct IAbilityAccess {
        virtual ~IAbilityAccess() = default;

        // Deterministic + allocation-free.
        // tagHashes lets AscensionGate do tag-based modifiers without including AbilityDef.
        virtual AbilityUsePolicy query(
            EntityID caster,
            AbilityID abilityId,
            std::string_view weaponClass,
            std::span<const std::uint32_t> tagHashes
        ) const noexcept = 0;
    };

} // namespace RF
