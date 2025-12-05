// File ViewModel.cpp (Profile.cpp)

#include "pch.h"
#include "../include/RiftAscension/ViewModel.hpp"

namespace RF::Ascension {

    static ClassId FromPrimaryClass(uint8_t primaryClass)
    {
        switch (primaryClass) {
        case 1: return ClassId::Solar;
        case 2: return ClassId::Glacial;
        case 3: return ClassId::Verdant;
        case 4: return ClassId::Rift;
        default: return ClassId::Solar;
        }
    }

    AscensionProfile BuildProfile(const RF::AscensionComponent& asc,
        uint16_t classLevel,
        const AscensionTreeDef& tree)
    {
        AscensionProfile p;
        p.cls = tree.cls;

        for (NodeSlot slot = 0; slot < AscensionComponent::kNodeCount; ++slot)
        {
            if (!tree.hasNode[slot])      continue;
            if (asc.nodeRanks[slot] == 0) continue;

            const NodeDef& n = tree.nodes[slot];
            if (classLevel < n.minLevel)  continue;

            p.classScalarMul *= n.classScalarMul;
            p.classCritChanceBonus += n.classCritChanceBonus;
            p.willRegenMul *= n.willRegenMul;

            p.aoeRadiusMul *= n.aoeRadiusMul;
            p.aoeScalarMul *= n.aoeScalarMul;
            p.dotDurationMul *= n.dotDurationMul;
            p.dotScalarMul *= n.dotScalarMul;
            p.shockPenetrationBonus += n.shockPenetrationBonus;
            p.kineticAttackSpeedMul *= n.kineticAttackSpeedMul;
            p.castSpeedMul *= n.castSpeedMul;

            p.buffDurationMul *= n.buffDurationMul;
            p.buffDamageMulBonus += n.buffDamageMulBonus;

            for (const auto& ab : n.abilityUnlockIds)
                p.unlockedAbilityIds.insert(ab);

            if (!n.targetAbilityId.empty())
            {
                auto& m = p.perAbility[n.targetAbilityId];
                m.scalarMul *= n.abilityScalarMul;
                m.critBonusAdd += n.abilityCritBonusAdd;
                m.consumeMul *= n.abilityConsumeMul;
                m.gcdReductionPct += n.gcdReductionPct;
            }
        }

        return p;
    }

}
