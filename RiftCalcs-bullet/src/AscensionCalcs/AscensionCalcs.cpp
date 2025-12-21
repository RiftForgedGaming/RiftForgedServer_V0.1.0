// AscensionCalcs.cpp

#include "pch.h"

#include <cmath>    // std::pow
#include <algorithm>

#include "include/RiftShared/Entity.hpp"
#include "include/RiftAscension/AscensionTypes.hpp"
#include "../../include/AscensionCalcs/AscensionCalcs.hpp"
#include "include/RiftAscension/IDataSource.hpp"   
static_assert(
    RF::AscensionComponent::kNodeCount == RF::Ascension::kMaxNodesPerTree,
    "AscensionComponent::kNodeCount must match Ascension::kMaxNodesPerTree"
    );

namespace RF::Calcs::Ascension {

    using RF::Ascension::NodeDef;
    using RF::Ascension::NodeSlot;
    using RF::Ascension::AscensionTreeDef;
    using RF::Ascension::ClassId;

    // --------------------
    // CanSpendNode
    // --------------------

    bool CanSpendNode(
        const RF::AscensionComponent& asc,
        const RF::Progression& prog,
        const NodeDef& node,
        SpendReason& outReason
    )
    {
        // Slot bounds / basic sanity
        if (node.slot >= RF::AscensionComponent::kNodeCount) {
            outReason.code = SpendReason::ClassLocked; // "invalid node" for now
            return false;
        }

        // Already bought? (for now we treat this as "locked")
        if (asc.nodeRanks[node.slot] > 0) {
            outReason.code = SpendReason::ClassLocked;
            return false;
        }

        // RP gating
        if (asc.resonanceAvailable < static_cast<uint16_t>(node.rpCost)) {
            outReason.code = SpendReason::NotEnoughRP;
            return false;
        }

        // Level gating (class level, not resonance level)
        if (prog.classLevel < node.minLevel) {
            outReason.code = SpendReason::BelowMinLevel;
            return false;
        }

        // Prereq gating
        for (NodeSlot prereq : node.prereqSlots) {
            if (prereq >= RF::AscensionComponent::kNodeCount) {
                outReason.code = SpendReason::PrereqMissing;
                return false;
            }
            if (asc.nodeRanks[prereq] == 0) {
                outReason.code = SpendReason::PrereqMissing;
                return false;
            }
        }

        outReason.code = SpendReason::Ok;
        return true;
    }

    // --------------------
    // SpendNode
    // --------------------

    bool SpendNode(
        RF::AscensionComponent& asc,
        RF::Progression& prog,
        const NodeDef& node,
        uint16_t                nodeSlot,
        SpendResult& out
    )
    {
        SpendReason reason{};
        if (!CanSpendNode(asc, prog, node, reason)) {
            out.nodeRankIncreased = false;
            out.nodeSlot = nodeSlot;
            // keep newRank as current rank for caller visibility
            out.newRank = (nodeSlot < RF::AscensionComponent::kNodeCount)
                ? asc.nodeRanks[nodeSlot]
                : 0;
            return false;
        }

        if (nodeSlot >= RF::AscensionComponent::kNodeCount) {
            out.nodeRankIncreased = false;
            out.nodeSlot = nodeSlot;
            out.newRank = 0;
            return false;
        }

        // Spend RP
        asc.resonanceAvailable =
            static_cast<uint16_t>(asc.resonanceAvailable - node.rpCost);
        asc.resonanceSpent =
            static_cast<uint16_t>(asc.resonanceSpent + node.rpCost);

        // Rank up (for now: 0 → 1 only; if you later add maxRank, enforce it here)
        uint8_t& rank = asc.nodeRanks[nodeSlot];
        rank = static_cast<uint8_t>(rank + 1);

        out.nodeRankIncreased = true;
        out.nodeSlot = nodeSlot;
        out.newRank = rank;

        // Ability unlocks from this node happen immediately on first rank
        if (rank > 0) {
            for (const auto& abilityId : node.abilityUnlockIds) {
                out.unlockedAbilities.push_back(abilityId);
            }
        }

        return true;
    }

    // --------------------
    // BuildProfile
    // --------------------

    AscensionProfile BuildProfile(
        const RF::AscensionComponent& asc,
        const RF::Progression& prog,
        const AscensionTreeDef& tree
    )
    {
        AscensionProfile profile{};

        // Defaults already set in struct ctor, but explicit here for clarity
        profile.solarScalarMul = 1.0f;
        profile.shockScalarMul = 1.0f;
        profile.globalCritBonus = 0.0f;
        profile.kineticAttackSpeedMul = 1.0f;

        for (uint16_t slot = 0; slot < RF::Ascension::kMaxNodesPerTree; ++slot) {
            if (!tree.hasNode[slot])
                continue;

            const NodeDef& node = tree.nodes[slot];
            const uint8_t  rank = asc.nodeRanks[slot];

            if (rank == 0)
                continue;

            const float r = static_cast<float>(rank);

            // Class-local scalar: interpret as "Solar" or "Rift" depending on tree.cls.
            switch (tree.cls) {
            case ClassId::Solar:
                if (node.classScalarMul != 1.0f) {
                    profile.solarScalarMul *= std::pow(node.classScalarMul, r);
                }
                break;

            case ClassId::Rift:
                if (node.classScalarMul != 1.0f) {
                    profile.shockScalarMul *= std::pow(node.classScalarMul, r);
                }
                break;

            default:
                // Glacial / Verdant etc. can get their own axes later.
                break;
            }

            // Global crit (classCritChanceBonus is per-node additive)
            if (node.classCritChanceBonus != 0.0f) {
                profile.globalCritBonus += node.classCritChanceBonus * r;
            }

            // Kinetic attack speed
            if (node.kineticAttackSpeedMul != 1.0f) {
                profile.kineticAttackSpeedMul *= std::pow(node.kineticAttackSpeedMul, r);
            }

            // Ability unlocks: if a node is ranked at all, its abilities are considered active.
            if (!node.abilityUnlockIds.empty()) {
                profile.unlockedAbilities.insert(
                    profile.unlockedAbilities.end(),
                    node.abilityUnlockIds.begin(),
                    node.abilityUnlockIds.end()
                );
            }

            // TODO (when you’re ready):
            //  - wire aoeRadiusMul / aoeScalarMul into a per-ability profile map
            //  - dotDurationMul / dotScalarMul
            //  - buffDurationMul / buffDamageMulBonus
            //  - per-ability mastery scalars (abilityScalarMul, abilityCritBonusAdd, etc.)
        }

        return profile;
    }
    inline AscensionProfile BuildProfileForClass(
        const RF::AscensionComponent& asc,
        const RF::Progression& prog,
        RF::Ascension::ClassId cls)
    {
        const auto& ds = RF::Ascension::GetJsonClassTrees(); // or GetJsonClassTrees()
        const auto& tree = ds.GetTree(cls);
        return BuildProfile(asc, prog, tree);
    }
} // namespace RF::Calcs::Ascension
