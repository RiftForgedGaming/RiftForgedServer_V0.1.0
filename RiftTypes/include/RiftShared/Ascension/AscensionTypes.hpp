#pragma once

#include <string>
#include <vector>
#include <array>
#include <cstdint>
#include <unordered_map>

#include "AscensionEnums.hpp"  // NodeKind, ClassId
#include "include/RiftShared/Ascension/Ascension.hpp" // For RF::kAscensionNodeCount

namespace RF::Ascension {

   using NodeSlot = uint16_t;
    static constexpr uint16_t kMaxNodesPerTree = RF::kAscensionNodeCount;

    // --- Progression Result Types ---

    enum class Deny : std::uint8_t {
        Ok = 0,
        InvalidSlot,
        AlreadyOwned,
        NotEnoughRP,
        LevelTooLow,
        MissingPrereq,
        WrongClassTree,
        TreeMismatch,
        None
    };

    struct SpendResult {
        bool ok{ false };
        Deny deny{ Deny::Ok };
        std::uint16_t newAvailable{ 0 };
        std::uint16_t newSpent{ 0 };

        static const SpendResult Success;
        static const SpendResult NotEnoughPoints;
 
    };

    inline const SpendResult SpendResult::Success{ true, Deny::Ok, 0, 0 };
    inline const SpendResult SpendResult::NotEnoughPoints{ false, Deny::NotEnoughRP, 0, 0 };

    // --- Grant & Modifier Sub-structs ---

    struct TagCooldownMod {
        std::vector<std::string> tags; // Sorted at load for determinism
        float cooldownRateMul = 1.0f;
    };

    struct AbilityMods {
        float scalarMul = 1.0f;
        float critBonusAdd = 0.0f;
        float consumeMul = 1.0f;
        float gcdReductionPct = 0.0f;
        float aoeRadiusMul = 1.0f;
        float dotDurationMul = 1.0f;
    };

    // --- Core Node Definition ---

    struct NodeDef {
        std::string id_string;               // "glacial_start_identity"
        NodeSlot    slot{};                  // 0..kMaxNodesPerTree-1
        NodeKind    kind{ NodeKind::Minor };
        uint32_t id_hash = 0;
        // Gating
        int rpCost = 0;
        int minLevel = 1;

        // Prereqs
        std::vector<NodeSlot> prereqSlots;
        std::vector<std::string> prereqIds;

        // Unlocks
        std::vector<std::string> abilityUnlockIds;
        std::vector<std::string> abilityGroupUnlockIds;
        std::string targetAbilityId; // For mastery nodes

        // --- Core Modifiers ---
        float classScalarMul = 1.0f;
        float classCritChanceBonus = 0.0f;
        float willRegenMul = 1.0f;

        float aoeRadiusMul = 1.0f; // Legacy
        float aoeScalarMul = 1.0f;
        float kineticAoeRadiusMul = 1.0f;
        float spellAoeRadiusMul = 1.0f;

        float dotDurationMul = 1.0f;
        float dotScalarMul = 1.0f;

        float shockPenetrationBonus = 0.0f;
        float radiantPenetrationBonus = 0.0f;
        float penetrationBonusAdd = 0.0f;

        float kineticAttackSpeedMul = 1.0f;
        float castSpeedMul = 1.0f;

        float buffDurationMul = 1.0f;
        float buffDamageMulBonus = 0.0f;

        float radiantCritChanceBonus = 0.0f;
        // Per-ability Mastery
        float abilityScalarMul = 1.0f;
        float abilityCritBonusAdd = 0.0f;
        float abilityConsumeMul = 1.0f;
        float gcdReductionPct = 0.0f;

        // Status Effects
        float searingDurationMul = 1.0f;
        int   extraSearingStacksOnCrit = 0;
        float overloadedDurationMul = 1.0f;
        float overloadedApplyChanceBonus = 0.0f;

        // Feature Scaling (Solar/Rift specific)
        float nukeScalarMul = 1.0f;
        float nukeCritChanceBonus = 0.0f;
        float chainRangeMul = 1.0f;
        float chainScalarMul = 1.0f;
        float locusRadiusMul = 1.0f;
        float locusPulseScalarMul = 1.0f;
        float forkScalarOfPrimaryMul = 1.0f;

        std::vector<TagCooldownMod> cooldownMods;
        bool isCornerstone = false;

        NodeDef() = default;
    };

    // --- Tree & Profile ---

    struct AscensionTreeDef {
        std::string schema;
        ClassId     cls{};
        int         maxResonancePoints = 0;

        std::array<NodeDef, kMaxNodesPerTree> nodes;
        std::array<bool, kMaxNodesPerTree> hasNode{};
    };

    struct Unlocks {
        std::vector<std::string> abilityIds;
        std::vector<std::string> groupIds;
    };

    struct Profile {
        uint16_t resonanceLevel{ 1 };
        uint16_t classLevel{ 1 };

        // Global stats (Calculated by summing active NodeDefs)
        float classScalarMul = 1.0f;
        float classCritChanceBonus = 0.0f;
        float willRegenMul = 1.0f;
        float aoeRadiusMul = 1.0f;
        float aoeScalarMul = 1.0f;
        float kineticAttackSpeedMul = 1.0f;
        float castSpeedMul = 1.0f;
        float penetrationBonus = 0.0f;

        struct PerAbility {
            std::string abilityId;
            AbilityMods mods;
        };
        std::vector<PerAbility> perAbility;

        Unlocks unlocks;
        std::vector<std::string> unlockedAbilities;
    };

} // namespace RF::Ascension