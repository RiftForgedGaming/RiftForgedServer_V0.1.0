#pragma once
#include <unordered_map>
#include <unordered_set>
#include <string>
#include "AscensionTypes.hpp"
#include "include/RiftShared/Entity.hpp"   // AscensionComponent

namespace RF::Ascension {

    struct AbilityMods
    {
        float scalarMul = 1.0f;
        float critBonusAdd = 0.0f;
        float consumeMul = 1.0f;
        float gcdReductionPct = 0.0f;
    };

    struct AscensionProfile
    {
        ClassId cls{};

        float classScalarMul = 1.0f;
        float classCritChanceBonus = 0.0f;
        float willRegenMul = 1.0f;

        float aoeRadiusMul = 1.0f;
        float aoeScalarMul = 1.0f;
        float dotDurationMul = 1.0f;
        float dotScalarMul = 1.0f;
        float shockPenetrationBonus = 0.0f;
        float kineticAttackSpeedMul = 1.0f;
        float castSpeedMul = 1.0f;

        float buffDurationMul = 1.0f;
        float buffDamageMulBonus = 0.0f;

        std::unordered_set<std::string> unlockedAbilityIds;
        std::unordered_map<std::string, AbilityMods> perAbility;
    };

    AscensionProfile BuildProfile(const RF::AscensionComponent& asc,
        uint16_t classLevel,
        const AscensionTreeDef& tree);
}
