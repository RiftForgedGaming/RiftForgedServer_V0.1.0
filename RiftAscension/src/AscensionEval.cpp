#include "pch.h"
#include "../include/RiftAscension/AscensionEval.hpp"

#include <algorithm>

namespace RF::Ascension {

    static bool HasNode_(const AscensionTreeDef& tree, NodeSlot s)
    {
        return s < kMaxNodesPerTree && tree.hasNode[s];
    }

    static const NodeDef* NodeOrNull_(const AscensionTreeDef& tree, NodeSlot s)
    {
        if (!HasNode_(tree, s)) return nullptr;
        return &tree.nodes[s];
    }

    static void SortUnique_(std::vector<std::string>& v)
    {
        std::sort(v.begin(), v.end());
        v.erase(std::unique(v.begin(), v.end()), v.end());
    }

    static bool SameTags_(const std::vector<std::string>& a, const std::vector<std::string>& b)
    {
        if (a.size() != b.size()) return false;
        for (size_t i = 0; i < a.size(); ++i)
            if (a[i] != b[i]) return false;
        return true;
    }

    static void MergeCooldownMod_(std::vector<TagCooldownMod>& dst, const TagCooldownMod& src)
    {
        for (auto& m : dst)
        {
            if (SameTags_(m.tags, src.tags))
            {
                m.cooldownRateMul *= src.cooldownRateMul;
                return;
            }
        }
        dst.push_back(src);
    }

    static void MergeAbilityMastery_(std::vector<AbilityMasteryMods>& dst,
        const std::string& id,
        const NodeDef& n)
    {
        auto it = std::lower_bound(dst.begin(), dst.end(), id,
            [](const AbilityMasteryMods& m, const std::string& key) { return m.abilityId < key; });

        if (it == dst.end() || it->abilityId != id)
            it = dst.insert(it, AbilityMasteryMods{ id });

        it->scalarMul *= n.abilityScalarMul;
        it->critBonusAdd += n.abilityCritBonusAdd;
        it->consumeMul *= n.abilityConsumeMul;
        it->gcdReductionPct += n.gcdReductionPct;

        it->aoeRadiusMul *= n.aoeRadiusMul;
        it->aoeScalarMul *= n.aoeScalarMul;

        it->kineticAoeRadiusMul *= n.kineticAoeRadiusMul;
        it->spellAoeRadiusMul *= n.spellAoeRadiusMul;
    }

    PurchaseCheck CanPurchase(const AscensionTreeDef& tree,
        const AscensionSpendState& st,
        NodeSlot slot)
    {
        PurchaseCheck r{};
        if (slot >= kMaxNodesPerTree)
        {
            r.fail = PurchaseFail::SlotOutOfRange;
            return r;
        }

        if (!tree.hasNode[slot])
        {
            r.fail = PurchaseFail::NodeMissing;
            return r;
        }

        if (st.owned.test(slot))
        {
            r.fail = PurchaseFail::AlreadyOwned;
            return r;
        }

        const NodeDef& n = tree.nodes[slot];

        if (st.classLevel < n.minLevel)
        {
            r.fail = PurchaseFail::LevelTooLow;
            r.requiredLevel = n.minLevel;
            return r;
        }

        for (NodeSlot pre : n.prereqSlots)
        {
            if (pre >= kMaxNodesPerTree || !st.owned.test(pre))
            {
                r.fail = PurchaseFail::MissingPrereq;
                r.firstMissingPrereq = pre;
                return r;
            }
        }

        const int remaining = tree.maxResonancePoints - st.spentRp;
        r.remainingRp = remaining;
        r.requiredRp = n.rpCost;

        if (n.rpCost > remaining)
        {
            r.fail = PurchaseFail::NotEnoughRp;
            return r;
        }

        return r;
    }

    bool Purchase(const AscensionTreeDef& tree,
        AscensionSpendState& st,
        NodeSlot slot,
        PurchaseCheck* outFail)
    {
        PurchaseCheck chk = CanPurchase(tree, st, slot);
        if (chk.fail != PurchaseFail::None)
        {
            if (outFail) *outFail = chk;
            return false;
        }

        const NodeDef& n = tree.nodes[slot];
        st.owned.set(slot);
        st.spentRp += n.rpCost;
        return true;
    }

    AscensionAggregates Evaluate(const AscensionTreeDef& tree,
        const AscensionSpendState& st)
    {
        AscensionAggregates a{};

        for (NodeSlot s = 0; s < kMaxNodesPerTree; ++s)
        {
            if (!st.owned.test(s)) continue;
            if (!tree.hasNode[s]) continue;

            const NodeDef& n = tree.nodes[s];

            for (const auto& id : n.abilityUnlockIds)
                a.unlockedAbilities.push_back(id);

            if (!n.targetAbilityId.empty())
                MergeAbilityMastery_(a.abilityMasteries, n.targetAbilityId, n);

            a.classScalarMul *= n.classScalarMul;
            a.classCritChanceBonus += n.classCritChanceBonus;
            a.willRegenMul *= n.willRegenMul;

            a.aoeRadiusMul *= n.aoeRadiusMul;
            a.aoeScalarMul *= n.aoeScalarMul;
            a.kineticAoeRadiusMul *= n.kineticAoeRadiusMul;
            a.spellAoeRadiusMul *= n.spellAoeRadiusMul;

            a.dotDurationMul *= n.dotDurationMul;
            a.dotScalarMul *= n.dotScalarMul;

            a.shockPenetrationBonus += n.shockPenetrationBonus;
            a.radiantPenetrationBonus += n.radiantPenetrationBonus;
            a.penetrationBonusAdd += n.penetrationBonusAdd;
            a.radiantCritChanceBonus += n.radiantCritChanceBonus;

            a.kineticAttackSpeedMul *= n.kineticAttackSpeedMul;
            a.castSpeedMul *= n.castSpeedMul;

            a.buffDurationMul *= n.buffDurationMul;
            a.buffDamageMulBonus += n.buffDamageMulBonus;

            a.searingDurationMul *= n.searingDurationMul;
            a.extraSearingStacksOnCrit += n.extraSearingStacksOnCrit;

            a.overloadedDurationMul *= n.overloadedDurationMul;
            a.overloadedApplyChanceBonus += n.overloadedApplyChanceBonus;

            a.nukeScalarMul *= n.nukeScalarMul;
            a.nukeCritChanceBonus += n.nukeCritChanceBonus;

            a.chainRangeMul *= n.chainRangeMul;
            a.chainScalarMul *= n.chainScalarMul;

            a.locusRadiusMul *= n.locusRadiusMul;
            a.locusPulseScalarMul *= n.locusPulseScalarMul;

            a.forkScalarOfPrimaryMul *= n.forkScalarOfPrimaryMul;

            if (n.isCornerstone)
                a.hasCornerstone = true;

            for (const auto& m : n.cooldownMods)
                MergeCooldownMod_(a.cooldownMods, m);
        }

        SortUnique_(a.unlockedAbilities);

        std::sort(a.cooldownMods.begin(), a.cooldownMods.end(),
            [](const TagCooldownMod& x, const TagCooldownMod& y) { return x.tags < y.tags; });

        return a;
    }

    std::array<NodeUiState, kMaxNodesPerTree> BuildUiState(const AscensionTreeDef& tree,
        const AscensionSpendState& st)
    {
        std::array<NodeUiState, kMaxNodesPerTree> ui{};

        for (NodeSlot s = 0; s < kMaxNodesPerTree; ++s)
        {
            NodeUiState& x = ui[s];
            x.owned = st.owned.test(s);

            if (!tree.hasNode[s])
            {
                x.canBuy = false;
                x.blockedBy = PurchaseFail::NodeMissing;
                continue;
            }

            if (x.owned)
            {
                x.canBuy = false;
                x.blockedBy = PurchaseFail::AlreadyOwned;
                continue;
            }

            PurchaseCheck chk = CanPurchase(tree, st, s);
            x.canBuy = (chk.fail == PurchaseFail::None);
            x.blockedBy = chk.fail;
            x.firstMissingPrereq = chk.firstMissingPrereq;
        }

        return ui;
    }

} // namespace RF::Ascension
