// RiftAscension/include/RiftAscenion/AscensionTypes.hpp (might belong in RiftTypes/include/RiftShared/Ascension?)
#pragma once

#include <string>
#include <vector>
#include <array>
#include <cstdint>

#include "AscensionEnums.hpp"              // NodeKind, ClassId, etc.
#include "include/RiftShared/Ascension/Ascension.hpp"

namespace RF::Ascension {

    using NodeSlot = uint16_t;

    // Tie tree size directly to AscensionComponent
    static constexpr uint16_t kMaxNodesPerTree = RF::kAscensionNodeCount;

    // Optional: used by cooldown-by-tags grants (cdr_for_tags_bonus)
    struct TagCooldownMod
    {
        std::vector<std::string> tags;  // sorted at load time for determinism
        float cooldownRateMul = 1.0f;   // multiplicative rate (1.05 = 5% faster)
    };

    struct NodeDef
    {
        NodeSlot   slot{};                    // 0..kMaxNodesPerTree-1
        NodeKind   kind{ NodeKind::Minor };   // default to minor

        // Cost / gating
        int        rpCost = 0;                // RP cost for buying this node once
        int        minLevel = 1;              // required *class* level

        // Prereq node slots (by index in this same tree)
        std::vector<NodeSlot> prereqSlots;

        // Ability unlocks
        std::vector<std::string> abilityUnlockIds; // id_path strings
        std::string              targetAbilityId;  // for mastery nodes

        // ------------------------------------------------------------
        // Core, always-available modifiers (existing)
        // ------------------------------------------------------------

        // Class-wide modifiers
        float classScalarMul = 1.0f;          // solar_scalar_mul / rift_scalar_mul / etc.
        float classCritChanceBonus = 0.0f;    // solar_crit_chance_bonus / rift_crit_chance_bonus
        float willRegenMul = 1.0f;

        // NOTE: aoeRadiusMul is legacy (pre domain-split). Keep for back-compat.
        // New code should prefer kineticAoeRadiusMul / spellAoeRadiusMul.
        float aoeRadiusMul = 1.0f;
        float aoeScalarMul = 1.0f;

        float dotDurationMul = 1.0f;
        float dotScalarMul = 1.0f;

        float shockPenetrationBonus = 0.0f;
        float kineticAttackSpeedMul = 1.0f;
        float castSpeedMul = 1.0f;

        // Buff / surge modifiers
        float buffDurationMul = 1.0f;
        float buffDamageMulBonus = 0.0f;      // radiant_damage_mul_bonus / shock_damage_mul_bonus

        // Per-ability mastery
        float abilityScalarMul = 1.0f;        // scalar_vs_class_base_mul
        float abilityCritBonusAdd = 0.0f;     // crit_bonus_add
        float abilityConsumeMul = 1.0f;       // searing_consume_mul / overloaded_consume_mul
        float gcdReductionPct = 0.0f;

        // Cornerstone marker (e.g. L20 capstones)
        bool  isCornerstone = false;

        // ------------------------------------------------------------
        // NEW: Keys currently present in JSON but not represented in NodeDef
        // (these were flagged by your bench coverage output)
        // ------------------------------------------------------------

        // --- Domain AoE (replaces generic aoeRadiusMul eventually) ---
        // kinetic: physical/kinetic attack domain (even if augmented with elements)
        // spell  : everything else (dots, targeted aoes, "spell type")
        float kineticAoeRadiusMul = 1.0f;     // kinetic_aoe_radius_mul
        float spellAoeRadiusMul = 1.0f;     // spell_aoe_radius_mul

        // --- Schools / generic ---
        float radiantPenetrationBonus = 0.0f; // radiant_penetration_bonus
        float radiantCritChanceBonus = 0.0f; // radiant_crit_chance_bonus
        float penetrationBonusAdd = 0.0f; // penetration_bonus_add

        // --- Status-related modifiers ---
        float searingDurationMul = 1.0f; // searing_duration_mul
        int   extraSearingStacksOnCrit = 0;    // extra_searing_stacks_on_crit

        float overloadedDurationMul = 1.0f; // overloaded_duration_mul
        float overloadedApplyChanceBonus = 0.0f; // overloaded_apply_chance_bonus

        // --- Feature mods (nuke / chain / locus / fork) ---
        float nukeScalarMul = 1.0f;      // solar_nuke_scalar_mul
        float nukeCritChanceBonus = 0.0f;      // solar_nuke_crit_chance_bonus

        float chainRangeMul = 1.0f;      // rift_chain_range_mul
        float chainScalarMul = 1.0f;      // rift_chain_scalar_mul

        float locusRadiusMul = 1.0f;      // rift_locus_radius_mul
        float locusPulseScalarMul = 1.0f;      // rift_locus_pulse_scalar_mul

        float forkScalarOfPrimaryMul = 1.0f;      // fork_scalar_of_primary_mul

        // --- Cooldown-by-tags rules ---
        std::vector<TagCooldownMod> cooldownMods;  // cdr_for_tags_bonus

        // Make MSVC happy for default construction
        NodeDef() = default;
    };

    struct AscensionTreeDef
    {
        std::string schema;                 // "solar_ascension_tree.v1"
        ClassId     cls{};                  // Solar / Glacial / Verdant / Rift
        int         maxResonancePoints = 0; // 20 for core tree

        // Node table (index == slot)
        std::array<NodeDef, kMaxNodesPerTree> nodes;
        std::array<bool, kMaxNodesPerTree> hasNode{};
    };

} // namespace RF::Ascension
