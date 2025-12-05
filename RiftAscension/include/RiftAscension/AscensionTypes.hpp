// AscensionTypes.hpp
#pragma once
#include <string>
#include <vector>
#include <array>

#include "AscensionEnums.hpp"              // NodeKind, ClassId, etc.
#include "include/RiftShared/Entity.hpp"   // AscensionComponent::kNodeCount

namespace RF::Ascension {

    using NodeSlot = uint16_t;

    // Tie tree size directly to AscensionComponent
    static constexpr uint16_t kMaxNodesPerTree = RF::AscensionComponent::kNodeCount;

    struct NodeDef
    {
        NodeSlot   slot{};                         // 0..kMaxNodesPerTree-1
        NodeKind   kind{ NodeKind::Minor };        // default to minor

        // Cost / gating
        int        rpCost = 0;                   // RP cost for buying this node once
        int        minLevel = 1;                   // required *class* level

        // Prereq node slots (by index in this same tree)
        std::vector<NodeSlot> prereqSlots;

        // Ability unlocks
        std::vector<std::string> abilityUnlockIds; // id_path strings
        std::string              targetAbilityId;  // for mastery nodes

        // Class-wide modifiers
        float classScalarMul = 1.0f;  // solar_scalar_mul / rift_scalar_mul / etc.
        float classCritChanceBonus = 0.0f;
        float willRegenMul = 1.0f;

        float aoeRadiusMul = 1.0f;
        float aoeScalarMul = 1.0f;
        float dotDurationMul = 1.0f;
        float dotScalarMul = 1.0f;
        float shockPenetrationBonus = 0.0f;
        float kineticAttackSpeedMul = 1.0f;
        float castSpeedMul = 1.0f;

        // Buff / surge modifiers
        float buffDurationMul = 1.0f;
        float buffDamageMulBonus = 0.0f;

        // Per-ability mastery
        float abilityScalarMul = 1.0f;
        float abilityCritBonusAdd = 0.0f;
        float abilityConsumeMul = 1.0f;
        float gcdReductionPct = 0.0f;

        // Cornerstone marker (e.g. L20 capstones)
        bool  isCornerstone = false;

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
