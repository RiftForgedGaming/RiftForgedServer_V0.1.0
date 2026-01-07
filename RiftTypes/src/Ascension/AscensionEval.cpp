#include "include/RiftShared/Ascension/AscensionEval.hpp"
#include <unordered_map>

namespace RF::Ascension {

    Profile EvaluateFullCharacter(
        const RF::AscensionSave& save,
        const RF::RiftProgressionSave& prog,
        const std::vector<AscensionTreeDef>& allTrees)
    {
        Profile globalProfile;
        globalProfile.resonanceLevel = save.resonanceLevel;
        globalProfile.classLevel = prog.coreClassLevel;

        // Use a map to aggregate per-ability mastery mods across different trees
        std::unordered_map<std::string, AbilityMods> masteryAggregator;

        for (const auto& tree : allTrees) {
            uint16_t offset = static_cast<uint16_t>(tree.cls) * 96;

            for (uint16_t localSlot = 0; localSlot < 96; ++localSlot) {
                uint16_t globalIdx = offset + localSlot;

                // Check persistence bitmask
                if (globalIdx < save.nodeRanks.size() && save.nodeRanks[globalIdx] > 0) {
                    if (!tree.hasNode[localSlot]) continue;

                    const auto& node = tree.nodes[localSlot];

                    // --- Global Stat Aggregation (Multiplicative) ---
                    globalProfile.classScalarMul *= node.classScalarMul;
                    globalProfile.willRegenMul *= node.willRegenMul;
                    globalProfile.aoeRadiusMul *= node.aoeRadiusMul;
                    globalProfile.aoeScalarMul *= node.aoeScalarMul;
                    globalProfile.kineticAttackSpeedMul *= node.kineticAttackSpeedMul;
                    globalProfile.castSpeedMul *= node.castSpeedMul;

                    // --- Global Stat Aggregation (Additive) ---
                    globalProfile.classCritChanceBonus += node.classCritChanceBonus;
                    globalProfile.penetrationBonus += node.penetrationBonusAdd;

                    // --- Ability Unlocks ---
                    for (const auto& ab : node.abilityUnlockIds) {
                        globalProfile.unlockedAbilities.push_back(ab);
                    }
                    for (const auto& grp : node.abilityGroupUnlockIds) {
                        globalProfile.unlockedAbilities.push_back(grp);
                    }

                    // --- Per-Ability Mastery Aggregation ---
                    if (!node.targetAbilityId.empty()) {
                        auto& m = masteryAggregator[node.targetAbilityId];
                        m.scalarMul *= node.abilityScalarMul;
                        m.critBonusAdd += node.abilityCritBonusAdd;
                        m.consumeMul *= node.abilityConsumeMul;
                        m.gcdReductionPct += node.gcdReductionPct;
                    }
                }
            }
        }

        // Finalize: Convert map to the vector in Profile
        for (auto& [id, mods] : masteryAggregator) {
            globalProfile.perAbility.push_back({ id, mods });
        }

        // System auto-unlocks
        if (globalProfile.resonanceLevel >= 5) {
            globalProfile.unlockedAbilities.push_back("L5_RiftSurge");
        }

        return globalProfile;
    }
}