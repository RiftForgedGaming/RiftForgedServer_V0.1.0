// File: AbilityPack.hpp

#pragma once

#include "AbilityTypes.hpp"
#include "include/RiftShared/Math.hpp" // For RF::Vec3
#include <unordered_map>
#include <vector>
#include <string>

namespace RiftAbilities {

    // AbilityTuning, AoeDef, ChainDef, and other necessary definitions
    // will be included via AbilityTypes.hpp.

    struct AbilityPack {
        std::string schema;
        Audience audience = Audience::Player;

        // Canonical lookup by numeric id and by path
        std::unordered_map<uint32_t, AbilityDef> by_id;
        std::unordered_map<std::string, uint32_t> id_by_path;

        // Here, we'll add the missing methods

        // Example: getting the position of an actor
        RF::Vec3 get_actor_pos(EntityID e) {
            // Implement your logic to retrieve the actor's position based on the EntityID
            return RF::Vec3{ 0, 0, 0 }; // Placeholder
        }

        // Example: getting the forward direction of an actor
        RF::Vec3 get_actor_forward(EntityID e) {
            // Implement your logic to retrieve the actor's forward direction
            return RF::Vec3{ 1, 0, 0 }; // Placeholder
        }

        // Example: querying radial area
        std::vector<RiftAbilities::RadialHit> query_radial(EntityID caster, const RF::Vec3& center, float r) {
            // Implement logic to perform radial query and return results
            return {}; // Placeholder
        }

        // Example: querying cone area
        std::vector<EntityID> query_cone(EntityID caster, float range_m, float arc_deg) {
            // Implement logic to perform cone query and return results
            return {}; // Placeholder
        }

        // Example: raycast query
        RiftAbilities::RaycastHit raycast(EntityID caster, const RF::Vec3& from, const RF::Vec3& to, uint32_t ignore) {
            // Implement raycast logic
            return {}; // Placeholder
        }

        // Example: rolling a critical hit
        bool roll_crit(EntityID caster, AbilityID abilityId, Tick tick, float bonus) {
            // Implement crit roll logic
            return false; // Placeholder
        }

        // Example: crit multiplier
        float crit_multiplier() {
            // Implement logic to return the crit multiplier
            return 1.0f; // Placeholder
        }

        // Example: pushing FX (effect) on a caster
        void push_fx(EntityID caster, const AbilityFX& fx) {
            // Implement logic to push FX (effects) onto the caster
        }

        // Additional helper methods
        bool is_valid(EntityID e) {
            // Implement the logic to check if an entity is valid (e.g., exists in the ability pack)
            return true; // Placeholder
        }

        float cooldown_remaining_s(EntityID e, uint32_t abilityId, Tick now) {
            // Implement logic to calculate cooldown remaining
            return 0.0f; // Placeholder
        }

        float will(EntityID e) {
            // Implement logic to get the current will of the entity
            return 100.0f; // Placeholder
        }

        bool spend_will(EntityID e, float amount) {
            // Implement logic to spend will from the entity
            return true; // Placeholder
        }

        void start_cooldown(EntityID e, uint32_t abilityId, Tick now, float cooldown_s) {
            // Implement logic to start a cooldown for an ability on the entity
        }
    };

} // namespace RiftAbilities
