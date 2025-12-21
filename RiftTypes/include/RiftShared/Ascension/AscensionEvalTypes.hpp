#pragma once
#include <array>
#include <bitset>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "AscensionTypes.hpp" // NodeDef, AscensionTreeDef, TagCooldownMod

namespace RF::Ascension {

    struct AscensionSpendState
    {
        std::bitset<kMaxNodesPerTree> owned{};
        int spentRp = 0;
        int classLevel = 1;
    };

    enum class PurchaseFail : uint8_t
    {
        None = 0,
        SlotOutOfRange,
        NodeMissing,
        AlreadyOwned,
        LevelTooLow,
        MissingPrereq,
        NotEnoughRp,
    };

    struct PurchaseCheck
    {
        PurchaseFail fail = PurchaseFail::None;
        NodeSlot firstMissingPrereq = 0;
        int requiredLevel = 0;
        int requiredRp = 0;
        int remainingRp = 0;
    };

    struct AbilityMasteryMods
    {
        std::string abilityId;

        float scalarMul = 1.0f;
        float critBonusAdd = 0.0f;
        float consumeMul = 1.0f;
        float gcdReductionPct = 0.0f;

        float aoeRadiusMul = 1.0f;
        float aoeScalarMul = 1.0f;

        float kineticAoeRadiusMul = 1.0f;
        float spellAoeRadiusMul = 1.0f;
    };

    struct AscensionAggregates
    {
        // Class-wide
        float classScalarMul = 1.0f;
        float classCritChanceBonus = 0.0f;
        float willRegenMul = 1.0f;

        // AoE sizing/scaling
        float aoeRadiusMul = 1.0f;
        float aoeScalarMul = 1.0f;
        float kineticAoeRadiusMul = 1.0f;
        float spellAoeRadiusMul = 1.0f;

        // Dots / status
        float dotDurationMul = 1.0f;
        float dotScalarMul = 1.0f;
        float searingDurationMul = 1.0f;
        int   extraSearingStacksOnCrit = 0;

        float overloadedDurationMul = 1.0f;
        float overloadedApplyChanceBonus = 0.0f;

        // Penetration / crit
        float shockPenetrationBonus = 0.0f;
        float radiantPenetrationBonus = 0.0f;
        float penetrationBonusAdd = 0.0f;
        float radiantCritChanceBonus = 0.0f;

        // Speeds
        float kineticAttackSpeedMul = 1.0f;
        float castSpeedMul = 1.0f;

        // Buff/surge
        float buffDurationMul = 1.0f;
        float buffDamageMulBonus = 0.0f;

        // Solar/Rift feature mods
        float nukeScalarMul = 1.0f;
        float nukeCritChanceBonus = 0.0f;

        float chainRangeMul = 1.0f;
        float chainScalarMul = 1.0f;

        float locusRadiusMul = 1.0f;
        float locusPulseScalarMul = 1.0f;

        float forkScalarOfPrimaryMul = 1.0f;

        bool  hasCornerstone = false;

        std::vector<TagCooldownMod> cooldownMods;          // merged deterministically
        std::vector<AbilityMasteryMods> abilityMasteries;  // sorted by abilityId
        std::vector<std::string> unlockedAbilities;        // sorted unique
    };

    struct NodeUiState
    {
        bool owned = false;
        bool canBuy = false;
        PurchaseFail blockedBy = PurchaseFail::None;
        NodeSlot firstMissingPrereq = 0;
    };

} // namespace RF::Ascension
