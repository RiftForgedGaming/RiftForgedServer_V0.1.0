#include "pch.h"
#include "../include/RiftAscension/AscensionTrees.hpp"

#include <unordered_map>

using namespace RF::Ascension;

namespace {

    struct StaticData : IDataSource {
        std::vector<BranchDef> vBranches;
        std::vector<ClusterDef> vClusters;
        std::vector<NodeDef>    vNodes;

        std::unordered_map<BranchId, size_t> idxBranch;
        std::unordered_map<ClusterId, size_t> idxCluster;
        std::unordered_map<NodeId, size_t> idxNode;

        // IDataSource
        const std::vector<BranchDef>& branches() const override { return vBranches; }
        const std::vector<ClusterDef>& clusters() const override { return vClusters; }
        const std::vector<NodeDef>& nodes()    const override { return vNodes; }

        std::optional<const BranchDef*> findBranch(BranchId id) const override {
            if (auto it = idxBranch.find(id); it != idxBranch.end())
                return &vBranches[it->second];
            return std::nullopt;
        }
        std::optional<const ClusterDef*> findCluster(ClusterId id) const override {
            if (auto it = idxCluster.find(id); it != idxCluster.end())
                return &vClusters[it->second];
            return std::nullopt;
        }
        std::optional<const NodeDef*> findNode(NodeId id) const override {
            if (auto it = idxNode.find(id); it != idxNode.end())
                return &vNodes[it->second];
            return std::nullopt;
        }

        // helpers to push and index
        void addBranch(const BranchDef& b) {
            idxBranch[b.id] = vBranches.size();
            vBranches.push_back(b);
        }
        void addCluster(const ClusterDef& c) {
            idxCluster[c.id] = vClusters.size();
            vClusters.push_back(c);
        }
        void addNode(const NodeDef& n) {
            idxNode[n.id] = vNodes.size();
            vNodes.push_back(n);
        }
    };

    // one-rank core ability
    static NodeDef MakeCoreAbility(NodeId id, BranchId b, ClassId owner, const char* name, AbilityId abilityToUnlock)
    {
        NodeDef n{};
        n.id = id; n.branch = b; n.kind = NodeKind::Ability; n.ownedByClass = owner;
        n.name = name; n.shortDesc = std::string("Unlocks ") + name; n.maxRank = 1;

        RankDef r{};
        r.reqs.push_back({ ReqKind::ClassLevelAtLeast, 1, {}, owner, SpecId::None, {} });
        r.costs.push_back({ CostKind::ResonancePoint, 1 });
        r.effects.push_back({ EffectKind::UnlockAbility, abilityToUnlock, "core", 0.f, false });

        n.ranks = { r };
        return n;
    }

    // 3-rank param modifier
    static NodeDef MakeThreeRankParam(NodeId id, BranchId b, ClassId owner, const char* name,
        AbilityId ab, const char* param, float perRankDeltaPct,
        NodeId requiresNode)
    {
        NodeDef n{};
        n.id = id; n.branch = b; n.kind = NodeKind::Modifier; n.ownedByClass = owner;
        n.name = name; n.shortDesc = name; n.maxRank = 3;

        RankDef r1{}, r2{}, r3{};

        if ((bool)requiresNode) {
            r1.reqs.push_back({ ReqKind::HasNode, 0, requiresNode, ClassId::None, SpecId::None, {} });
        }
        r1.costs.push_back({ CostKind::ResonancePoint, 1 });
        r1.effects.push_back({ EffectKind::ModifyParam, ab, param, perRankDeltaPct, true });

        r2.costs.push_back({ CostKind::ResonancePoint, 1 });
        r2.effects.push_back({ EffectKind::ModifyParam, ab, param, perRankDeltaPct, true });

        r3.costs.push_back({ CostKind::ResonancePoint, 1 });
        r3.effects.push_back({ EffectKind::ModifyParam, ab, param, perRankDeltaPct, true });

        n.ranks = { r1, r2, r3 };
        return n;
    }

    static void BuildAllTrees(StaticData& D)
    {
        // Branch IDs
        BranchId solarB{ 1 }, frostB{ 2 }, verdB{ 3 }, riftB{ 4 };
        // Cluster IDs
        ClusterId solarC{ 101 }, frostC{ 201 }, verdC{ 301 }, riftC{ 401 };
        // Node IDs
        NodeId solarCore{ 1001 }, frostCore{ 2001 }, verdCore{ 3001 }, riftCore{ 4001 };

        // ---- SOLAR ----
        {
            auto core = MakeCoreAbility(solarCore, solarB, ClassId::Solar, "Solar Burst", AbilityId{ 20001 });
            auto modR = MakeThreeRankParam(NodeId{ 1002 }, solarB, ClassId::Solar,
                "Radiant Burn Radius +10%/rank",
                AbilityId{ 20001 }, "burn.radius%", +10.f, solarCore);

            D.addNode(core);
            D.addNode(modR);

            ClusterDef C{ solarC, solarB, "Solar Core", { core.id, modR.id } };
            D.addCluster(C);

            BranchDef B{};
            B.id = solarB; B.name = "Solar Path"; B.classId = ClassId::Solar;
            B.clusters = { C.id };
            D.addBranch(B);
        }

        // ---- FROST ----
        {
            auto core = MakeCoreAbility(frostCore, frostB, ClassId::Frost, "Glacial Spear", AbilityId{ 21001 });
            auto mod = MakeThreeRankParam(NodeId{ 2002 }, frostB, ClassId::Frost,
                "Chill Duration +10%/rank",
                AbilityId{ 21001 }, "chill.duration%", +10.f, frostCore);

            D.addNode(core);
            D.addNode(mod);

            ClusterDef C{ frostC, frostB, "Frost Core", { core.id, mod.id } };
            D.addCluster(C);

            BranchDef B{}; B.id = frostB; B.name = "Frost Path"; B.classId = ClassId::Frost; B.clusters = { C.id };
            D.addBranch(B);
        }

        // ---- VERDANT ----
        {
            auto core = MakeCoreAbility(verdCore, verdB, ClassId::Verdant, "Thorn Volley", AbilityId{ 22001 });
            auto mod = MakeThreeRankParam(NodeId{ 3002 }, verdB, ClassId::Verdant,
                "Bleed Chance +8%/rank",
                AbilityId{ 22001 }, "bleed.chance%", +8.f, verdCore);

            D.addNode(core);
            D.addNode(mod);

            ClusterDef C{ verdC, verdB, "Verdant Core", { core.id, mod.id } };
            D.addCluster(C);

            BranchDef B{}; B.id = verdB; B.name = "Verdant Path"; B.classId = ClassId::Verdant; B.clusters = { C.id };
            D.addBranch(B);
        }

        // ---- RIFT ----
        {
            auto core = MakeCoreAbility(riftCore, riftB, ClassId::Rift, "Void Lance", AbilityId{ 23001 });
            auto mod = MakeThreeRankParam(NodeId{ 4002 }, riftB, ClassId::Rift,
                "Void Lance Damage +6%/rank",
                AbilityId{ 23001 }, "damage%", +6.f, riftCore);

            D.addNode(core);
            D.addNode(mod);

            ClusterDef C{ riftC, riftB, "Rift Core", { core.id, mod.id } };
            D.addCluster(C);

            BranchDef B{}; B.id = riftB; B.name = "Rift Path"; B.classId = ClassId::Rift; B.clusters = { C.id };
            D.addBranch(B);
        }
    }

    StaticData& Singleton()
    {
        static StaticData S;
        static bool built = false;
        if (!built) { BuildAllTrees(S); built = true; }
        return S;
    }

} // anon

// Public API
const IDataSource& RF::Ascension::GetDefaultClassTrees() { return Singleton(); }

bool RF::Ascension::CanAccessClass(ClassId cls,
    uint16_t resonanceLevel,
    const int pcClassLevels[4],
    const AccessRules& rules)
{
    if (cls == ClassId::None) return false;
    const int idx = (int)cls;
    const bool hasClass = (idx >= 0 && idx < 4 && pcClassLevels[idx]>0);
    if (!hasClass) return false;

    int primaryIdx = -1;
    for (int i = 0; i < 4; i++) if (pcClassLevels[i] > 0) { primaryIdx = i; break; }

    if (primaryIdx < 0) return false;
    if (resonanceLevel >= rules.multiclassResLevel) return true;
    return idx == primaryIdx;
}

bool RF::Ascension::BranchAccessibleForPlayer(const BranchDef& branch,
    uint16_t resonanceLevel,
    const int pcClassLevels[4],
    const AccessRules& rules)
{
    if (branch.classId != ClassId::None)
        return CanAccessClass(branch.classId, resonanceLevel, pcClassLevels, rules);

    if (branch.specId != SpecId::None)
        return !rules.hideUngatedSpecBranches;

    return true;
}
