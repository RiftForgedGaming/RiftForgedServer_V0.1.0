// File: include/RiftAbilitiesGate/RiftAbilitiesGate.hpp
#pragma once
#include "include/RiftShared/Abilities/AbilityDef.hpp"
#include "include/RiftShared/Ids.hpp"
#include "include/RiftShared/Math.hpp"
#include <unordered_map>
#include <vector>
#include <string>
using AbilityDef = RiftAbilities::AbilityDef;

namespace RiftAbilitiesGate {

    struct GateContext {
        // Context for the ability gate. It contains state for the gate (like the caster, target, etc.)
        RF::EntityID caster;
        RF::EntityID target;
        float damageBonus{ 0.0f };
        float casterCritBase{ 0.0f };
        bool isCrit{ false };
        bool isValid{ true };  // Whether the ability is valid to use

        // Additional state related to abilities can be added here (e.g., cooldowns, resource costs)
    };

    struct AbilityGateResult {
        bool success{ false };
        float damage{ 0.0f };
        bool crit{ false };
        std::vector<std::string> appliedStatuses;
        std::vector<std::string> errors;  // Errors during gating
    };

    class AbilityGate {
    public:
        // Execute an ability based on GateContext (caster, target, etc.)
        AbilityGateResult ApplyAbility(
            const AbilityDef& ability,
            const GateContext& context
        );

        // Roll for crit chance
        bool RollCrit(const AbilityDef& ability, const GateContext& context);

        // Apply damage logic
        float ApplyDamage(const AbilityDef& ability, const GateContext& context);

        // Apply status effects based on ability's status list
        void ApplyStatuses(const AbilityDef& ability, const GateContext& context);

        // Check if an ability can be used (e.g., check for cooldown, resources, etc.)
        bool CanUseAbility(const AbilityDef& ability, const GateContext& context);

        // Other gates for ability interactions (e.g., special effects, etc.)
        void ApplySpecialEffects(const AbilityDef& ability, const GateContext& context);
    };

}
