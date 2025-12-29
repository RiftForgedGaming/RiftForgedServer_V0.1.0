// File: AbilityDef.hpp

#pragma once

#include "include/RiftShared/Abilities/AbilityTypes.hpp"        // For AbilityKind, Audience, etc.
#include "include/RiftShared/Math.hpp"  // For RF::Vec3 (if required in AbilityDef)
#include <string>
#include <unordered_map>
#include <vector>
#include <optional>

namespace RiftAbilities {

    // Struct for tuning an ability's performance
    struct AbilityTuning {
        float scalar_vs_class_base = 1.f;  // Scalar modifier for different classes
        DamageBundle bundle{};              // Damage components for the ability
        std::unordered_map<std::string, float> consume_muls; // status_name -> multiplier
        float scalarVsBase = 1.0f;          // Base scalar for the ability
    };

    // Defines the area of effect (AoE) for abilities
    struct AoeDef {
        float radius_m = 0.f;              // Radius of the AoE in meters
        float falloff_min_pct = 1.f;       // Minimum percentage for falloff scaling
    };

    // Defines how ability chains work (if the ability jumps to other targets)
    struct ChainDef {
        int max_jumps = 0;                 // Maximum number of jumps
        float range_m = 0.f;               // Range per jump
        std::vector<float> falloff;        // Falloff scaling for each jump
    };

    // Defines locus of effects (e.g., a stationary AoE)
    struct LocusDef {
        float radius_m = 0.f;              // Radius of the locus in meters
        float duration_s = 0.f;            // Duration of the locus
        float pulse_every_s = 0.f;         // Pulse interval for repeated effects
        float pulse_scalar_vs_class = 0.f; // Scaling for pulses based on class
    };

    // Defines a status effect applied by an ability
    struct StatusApplyDef {
        std::string name;                           // The name of the status
        std::optional<float> duration_override_s;   // Optional override for status duration
    };

    // The main ability definition
    struct AbilityDef {
        // Identity of the ability
        std::string id_path;                   // Path/ID for ability (unique identifier)
        uint32_t id_hash = 0;                  // Hash of the ID path (or separate numeric ID table)
        std::string name;                      // Name of the ability
        int level = 0;                         // Ability level
        AbilityKind kind = AbilityKind::Kinetic;  // Type of ability (e.g., Kinetic, Spell)
        Audience audience = Audience::Player;  // Audience (Player, Monster, Boss)
        std::string className;                 // Class name (for classification)

        // Core attributes of the ability
        float will_cost = 0.f;                // Will cost to use the ability
        float cooldown_s = 0.f;               // Cooldown for the ability
        float crit_bonus = 0.f;               // Critical chance bonus (additive)

        AbilityTuning tuning{};               // Ability tuning parameters

        // Area of effect (AoE) properties
        AoeDef aoe{};                         // AoE effect definition

        // Chain properties (if the ability jumps between targets)
        ChainDef chain{};                     // Chain effect definition

        // Locus properties (if the ability affects a stationary area)
        LocusDef locus{};                     // Locus effect definition

        // Variants for the ability (different forms for different weapon types)
        std::unordered_map<std::string, VariantDef> variants; // Variant definitions (e.g., "Melee", "Gun")

        // Statuses applied by the ability (e.g., "Frozen", "Stunned")
        std::vector<StatusApplyDef> applies;  // List of statuses applied

        // Consumed muls are part of ability tuning (consume_muls map)
        std::unordered_map<std::string, float> consumes;

        // Native extensions, such as specific handler names (e.g., for special abilities like Riftstep)
        NativeBinding native{};               // Native extensions (e.g., special ability handlers)
        std::optional<RiftstepParams> riftstep; // Optional Riftstep parameters for teleportation abilities

        // Tags for categorizing abilities (e.g., "damage", "support")
        std::vector<std::string> tags;        // Tags for the ability
        std::vector<std::uint32_t> tag_hashes; // fnv1a32(tag)
    };

} // namespace RiftAbilities
