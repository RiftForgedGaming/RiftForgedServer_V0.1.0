// InMemoryDataSource.cpp
#include "pch.h"
#include "../include/RiftAscension/IDataSource.hpp"
#include <unordered_map>
#include <initializer_list>

using namespace RF::Ascension;

namespace {

    // ---------- Helpers for quick authoring ----------

    // 3-rank "ability" node template with level gates 1/5/10 and costs 1/2/3.
    static void Make3RankAbility(
        NodeDef& nd, BranchId branch, ClusterId cluster,
        ClassId ownerClass, uint32_t nodeId, AbilityId ability,
        const char* name, const char* desc,
        std::initializer_list<const char*> tags)
    {
        nd = {};
        nd.id = NodeId{ nodeId };
        nd.kind = NodeKind::Ability;
        nd.branch = branch;
        nd.cluster = cluster;
        nd.ownedByClass = ownerClass;
        nd.name = name;
        nd.shortDesc = desc;
        nd.maxRank = 3;
        nd.tags.assign(tags.begin(), tags.end());
        nd.ranks.resize(3);

        // r1
        nd.ranks[0].reqs.push_back({ ReqKind::ClassLevelAtLeast, 1, {}, ownerClass });
        nd.ranks[0].costs.push_back({ CostKind::ResonancePoint, 1 });
        nd.ranks[0].effects.push_back({ EffectKind::UnlockAbility, ability, "", 0.f, false });

        // r2
        nd.ranks[1].reqs.push_back({ ReqKind::ClassLevelAtLeast, 5, {}, ownerClass });
        nd.ranks[1].costs.push_back({ CostKind::ResonancePoint, 2 });
        nd.ranks[1].effects.push_back({ EffectKind::ModifyParam, ability, "power.%", 12.f, false });

        // r3
        nd.ranks[2].reqs.push_back({ ReqKind::ClassLevelAtLeast, 10, {}, ownerClass });
        nd.ranks[2].costs.push_back({ CostKind::ResonancePoint, 3 });
        nd.ranks[2].effects.push_back({ EffectKind::ModifyParam, ability, "aoe.radius%", 15.f, false });
    }

    // 3-rank "utility" node template (e.g., cooldowns, sustain)
    static void Make3RankUtility(
        NodeDef& nd, BranchId branch, ClusterId cluster,
        ClassId ownerClass, uint32_t nodeId, AbilityId ability,
        const char* name, const char* desc,
        std::initializer_list<const char*> tags)
    {
        nd = {};
        nd.id = NodeId{ nodeId };
        nd.kind = NodeKind::Utility;
        nd.branch = branch;
        nd.cluster = cluster;
        nd.ownedByClass = ownerClass;
        nd.name = name;
        nd.shortDesc = desc;
        nd.maxRank = 3;
        nd.tags.assign(tags.begin(), tags.end());
        nd.ranks.resize(3);

        // r1: unlock utility effect at Lv1, cost 1
        nd.ranks[0].reqs.push_back({ ReqKind::ClassLevelAtLeast, 1, {}, ownerClass });
        nd.ranks[0].costs.push_back({ CostKind::ResonancePoint, 1 });
        nd.ranks[0].effects.push_back({ EffectKind::AddPassiveStat, ability, "cdr.%", 6.f, false });

        // r2: Lv7, cost 2
        nd.ranks[1].reqs.push_back({ ReqKind::ClassLevelAtLeast, 7, {}, ownerClass });
        nd.ranks[1].costs.push_back({ CostKind::ResonancePoint, 2 });
        nd.ranks[1].effects.push_back({ EffectKind::AddPassiveStat, ability, "stamina.regen%", 8.f, false });

        // r3: Lv12, cost 3
        nd.ranks[2].reqs.push_back({ ReqKind::ClassLevelAtLeast, 12, {}, ownerClass });
        nd.ranks[2].costs.push_back({ CostKind::ResonancePoint, 3 });
        nd.ranks[2].effects.push_back({ EffectKind::AddPassiveStat, ability, "cdr.%", 6.f, false });
    }

    // 5-rank "modifier" node template for small stat sinks (cost 1/1/1/2/2)
    static void Make5RankModifier(
        NodeDef& nd, BranchId branch, ClusterId cluster,
        ClassId ownerClass, uint32_t nodeId,
        const char* name, const char* desc, const char* statKey,
        float perRank, std::initializer_list<const char*> tags)
    {
        nd = {};
        nd.id = NodeId{ nodeId };
        nd.kind = NodeKind::Modifier;
        nd.branch = branch;
        nd.cluster = cluster;
        nd.ownedByClass = ownerClass;
        nd.name = name;
        nd.shortDesc = desc;
        nd.maxRank = 5;
        nd.tags.assign(tags.begin(), tags.end());
        nd.ranks.resize(5);

        for (int r = 0; r < 5; ++r) {
            // scale mild requirement (Lv 1/3/5/7/9)
            nd.ranks[r].reqs.push_back({ ReqKind::ClassLevelAtLeast, 1 + 2 * r, {}, ownerClass });
            // cost: 1/1/1/2/2
            int cost = (r < 3) ? 1 : 2;
            nd.ranks[r].costs.push_back({ CostKind::ResonancePoint, cost });
            nd.ranks[r].effects.push_back({ EffectKind::AddPassiveStat, AbilityId{}, statKey, perRank, false });
        }
    }

    // Convenience for adding a cluster with several nodes.
    struct ClusterBuilder {
        BranchId bid;
        ClusterId cid;
        ClassId cls;
        std::vector<NodeId> produced;

        void add(NodeDef& nd, std::vector<NodeDef>& outNodes, ClusterDef& cl) {
            outNodes.push_back(nd);
            cl.nodes.push_back(nd.id);
            produced.push_back(nd.id);
        }
    };

    // ---------- Data source implementation ----------

    struct InMem : IDataSource {
        std::vector<BranchDef>  b_;
        std::vector<ClusterDef> c_;
        std::vector<NodeDef>    n_;
        std::unordered_map<uint32_t, const BranchDef*>  bm_;
        std::unordered_map<uint32_t, const ClusterDef*> cm_;
        std::unordered_map<uint32_t, const NodeDef*>    nm_;

        // Unique id cursors (keeps ids tidy by class range)
        struct IdRanges {
            uint32_t nodeBase, nodeCur;
            uint32_t abilityBase, abilityCur;
            uint32_t clusterBase, clusterCur;
        };

        static IdRanges MakeRange(uint32_t nBase, uint32_t aBase, uint32_t cBase) {
            return IdRanges{ nBase, nBase, aBase, aBase, cBase, cBase };
        }
        static uint32_t NextNode(IdRanges& r) { return r.nodeCur++; }
        static AbilityId NextAbility(IdRanges& r) { return AbilityId{ r.abilityCur++ }; }
        static ClusterId NextCluster(IdRanges& r) { return ClusterId{ r.clusterCur++ }; }

        InMem() {
            std::puts("[DS] ctor begin"); std::fflush(stdout);

            auto solar = MakeRange(1000, 5000, 100);
            auto frost = MakeRange(2000, 6000, 200);
            auto verd = MakeRange(3000, 7000, 300);
            auto rift = MakeRange(4000, 8000, 400);
            std::puts("[DS] ranges built"); std::fflush(stdout);

            std::puts("[DS] BuildBranch Solar");  std::fflush(stdout);
            BuildBranch(BranchId{ 1 }, "Solar", ClassId::Solar, solar,
                { "Solar Offense","Solar Defense","Solar Utility","Solar Surge","Solar Mastery","Solar Capstone" });

            std::puts("[DS] BuildBranch Frost");  std::fflush(stdout);
            BuildBranch(BranchId{ 2 }, "Frost", ClassId::Frost, frost,
                { "Frost Offense","Frost Defense","Frost Utility","Frost Surge","Frost Mastery","Frost Capstone" });

            std::puts("[DS] BuildBranch Verdant");  std::fflush(stdout);
            BuildBranch(BranchId{ 3 }, "Verdant", ClassId::Verdant, verd,
                { "Verdant Offense","Verdant Defense","Verdant Utility","Verdant Surge","Verdant Mastery","Verdant Capstone" });

            std::puts("[DS] BuildBranch Rift");  std::fflush(stdout);
            BuildBranch(BranchId{ 4 }, "Rift", ClassId::Rift, rift,
                { "Rift Offense","Rift Defense","Rift Utility","Rift Surge","Rift Mastery","Rift Capstone" });

            std::printf("[DS] branches=%zu clusters=%zu nodes=%zu (pre-map)\n", b_.size(), c_.size(), n_.size());
            std::fflush(stdout);

            for (auto& x : b_) bm_[x.id.v] = &x;
            for (auto& x : c_) cm_[x.id.v] = &x;
            for (auto& x : n_) nm_[x.id.v] = &x;

            std::puts("[DS] ctor end"); std::fflush(stdout);
        }


        void BuildBranch(BranchId bid, const char* bname, ClassId cls, IdRanges& ids,
            std::initializer_list<const char*> clusterTitles)
        {
            BranchDef br{};
            br.id = bid;
            br.name = bname;
            br.classId = cls;

            // iterate clusters (6)
            int ci = 0;
            for (auto* title : clusterTitles) {
                ClusterDef cl{};
                cl.id = NextCluster(ids);
                cl.branch = bid;
                cl.title = title;

                ClusterBuilder cb{ bid, cl.id, cls };

                // Fill nodes for each cluster differently
                switch (ci) {
                case 0: BuildOffense(cb, ids, br, cl, bname); break;
                case 1: BuildDefense(cb, ids, br, cl, bname); break;
                case 2: BuildUtility(cb, ids, br, cl, bname); break;
                case 3: BuildSurge(cb, ids, br, cl, bname);   break;
                case 4: BuildMastery(cb, ids, br, cl, bname); break;
                default: BuildCapstone(cb, ids, br, cl, bname); break;
                }

                // push cluster + record on branch
                c_.push_back(cl);
                br.clusters.push_back(cl.id);
                ++ci;
            }

            b_.push_back(br);
        }

        // ----- Per-cluster builders -----

        void BuildOffense(ClusterBuilder& cb, IdRanges& ids, BranchDef& /*br*/, ClusterDef& cl, const char* prefix) {
            // 1 ability + 3 modifiers
            {
                NodeDef nd{};
                auto nid = NextNode(ids);
                auto aid = NextAbility(ids);
                Make3RankAbility(nd, cb.bid, cb.cid, cb.cls, nid, aid,
                    (std::string(prefix) + " Strike").c_str(),
                    "Core offensive ability. Ranks scale damage and AoE.",
                    { "Offense","Core","Ability" });
                cb.add(nd, n_, cl);
            }
            {
                NodeDef nd{};
                Make5RankModifier(nd, cb.bid, cb.cid, cb.cls, NextNode(ids),
                    (std::string(prefix) + " Precision").c_str(),
                    "Critical strike chance per rank.",
                    "crit.chance.%", 1.8f,
                    { "Offense","Crit" });
                cb.add(nd, n_, cl);
            }
            {
                NodeDef nd{};
                Make5RankModifier(nd, cb.bid, cb.cid, cb.cls, NextNode(ids),
                    (std::string(prefix) + " Brutality").c_str(),
                    "Critical damage per rank.",
                    "crit.damage.%", 2.5f,
                    { "Offense","Crit" });
                cb.add(nd, n_, cl);
            }
            {
                NodeDef nd{};
                Make5RankModifier(nd, cb.bid, cb.cid, cb.cls, NextNode(ids),
                    (std::string(prefix) + " Momentum").c_str(),
                    "Attack speed per rank.",
                    "attack.speed.%", 1.6f,
                    { "Offense","Speed" });
                cb.add(nd, n_, cl);
            }
        }

        void BuildDefense(ClusterBuilder& cb, IdRanges& ids, BranchDef& /*br*/, ClusterDef& cl, const char* prefix) {
            // 1 ability + 3 modifiers
            {
                NodeDef nd{};
                auto nid = NextNode(ids);
                auto aid = NextAbility(ids);
                Make3RankAbility(nd, cb.bid, cb.cid, cb.cls, nid, aid,
                    (std::string(prefix) + " Bulwark").c_str(),
                    "Defensive ability. Ranks enhance mitigation & max HP.",
                    { "Defense","Ability" });
                // tweak effects text keys for defense flavor
                nd.ranks[1].effects[0].param = "mitigation.%";
                nd.ranks[2].effects[0].param = "maxhp.%";
                cb.add(nd, n_, cl);
            }
            {
                NodeDef nd{};
                Make5RankModifier(nd, cb.bid, cb.cid, cb.cls, NextNode(ids),
                    (std::string(prefix) + " Fortitude").c_str(),
                    "Max HP per rank.",
                    "maxhp.%", 2.0f,
                    { "Defense","HP" });
                cb.add(nd, n_, cl);
            }
            {
                NodeDef nd{};
                Make5RankModifier(nd, cb.bid, cb.cid, cb.cls, NextNode(ids),
                    (std::string(prefix) + " Resolve").c_str(),
                    "Will (mana) per rank.",
                    "will.%", 2.0f,
                    { "Defense","Will" });
                cb.add(nd, n_, cl);
            }
            {
                NodeDef nd{};
                Make5RankModifier(nd, cb.bid, cb.cid, cb.cls, NextNode(ids),
                    (std::string(prefix) + " Guard").c_str(),
                    "Flat damage reduction per rank.",
                    "flat.dr", 0.8f,
                    { "Defense","DR" });
                cb.add(nd, n_, cl);
            }
        }

        void BuildUtility(ClusterBuilder& cb, IdRanges& ids, BranchDef& /*br*/, ClusterDef& cl, const char* prefix) {
            // 2 utilities + 2 modifiers
            {
                NodeDef nd{};
                Make3RankUtility(nd, cb.bid, cb.cid, cb.cls,
                    NextNode(ids), NextAbility(ids),
                    (std::string(prefix) + " Flow").c_str(),
                    "Cooldown optimization and sustain.",
                    { "Utility","Sustain" });
                cb.add(nd, n_, cl);
            }
            {
                NodeDef nd{};
                Make3RankUtility(nd, cb.bid, cb.cid, cb.cls,
                    NextNode(ids), NextAbility(ids),
                    (std::string(prefix) + " Focus").c_str(),
                    "RiftStep synergy: refunds energy on step.",
                    { "Utility","RiftStep" });
                // flavor tweaks
                nd.ranks[0].effects[0].param = "riftstep.refund.%";
                nd.ranks[1].effects[0].param = "will.regen.%";
                cb.add(nd, n_, cl);
            }
            {
                NodeDef nd{};
                Make5RankModifier(nd, cb.bid, cb.cid, cb.cls, NextNode(ids),
                    (std::string(prefix) + " Alacrity").c_str(),
                    "Movement speed per rank.",
                    "move.speed.%", 1.2f,
                    { "Utility","Speed" });
                cb.add(nd, n_, cl);
            }
            {
                NodeDef nd{};
                Make5RankModifier(nd, cb.bid, cb.cid, cb.cls, NextNode(ids),
                    (std::string(prefix) + " Discipline").c_str(),
                    "Global cooldown reduction per rank.",
                    "gcd.%", 0.8f,
                    { "Utility","GCD" });
                cb.add(nd, n_, cl);
            }
        }

        void BuildSurge(ClusterBuilder& cb, IdRanges& ids, BranchDef& /*br*/, ClusterDef& cl, const char* prefix) {
            // 1 ability (surge-style) + 3 modifiers
            {
                NodeDef nd{};
                auto nid = NextNode(ids);
                auto aid = NextAbility(ids);
                Make3RankAbility(nd, cb.bid, cb.cid, cb.cls, nid, aid,
                    (std::string(prefix) + " Surge").c_str(),
                    "Short burst window: damage/defense spike.",
                    { "Surge","Window" });
                // effect keys themed to “surge windows”
                nd.ranks[1].effects[0].param = "surge.power.%";
                nd.ranks[2].effects[0].param = "surge.duration.ms";
                cb.add(nd, n_, cl);
            }
            {
                NodeDef nd{};
                Make5RankModifier(nd, cb.bid, cb.cid, cb.cls, NextNode(ids),
                    (std::string(prefix) + " Catalyst").c_str(),
                    "On ability use: minor power bonus per rank.",
                    "ability.proc.power.%", 0.6f,
                    { "Surge","Proc" });
                cb.add(nd, n_, cl);
            }
            {
                NodeDef nd{};
                Make5RankModifier(nd, cb.bid, cb.cid, cb.cls, NextNode(ids),
                    (std::string(prefix) + " Conduction").c_str(),
                    "Surge cooldown recovery per rank.",
                    "surge.cdr.%", 1.4f,
                    { "Surge","CDR" });
                cb.add(nd, n_, cl);
            }
            {
                NodeDef nd{};
                Make5RankModifier(nd, cb.bid, cb.cid, cb.cls, NextNode(ids),
                    (std::string(prefix) + " Tempo").c_str(),
                    "Haste during surge per rank.",
                    "surge.haste.%", 1.6f,
                    { "Surge","Haste" });
                cb.add(nd, n_, cl);
            }
        }

        void BuildMastery(ClusterBuilder& cb, IdRanges& ids, BranchDef& /*br*/, ClusterDef& cl, const char* prefix) {
            // 4 modifiers: mastery-ish passive sinks
            {
                NodeDef nd{};
                Make5RankModifier(nd, cb.bid, cb.cid, cb.cls, NextNode(ids),
                    (std::string(prefix) + " Mastery: Core").c_str(),
                    "Core damage scaling per rank.",
                    "core.damage.%", 1.5f,
                    { "Mastery","Damage" });
                cb.add(nd, n_, cl);
            }
            {
                NodeDef nd{};
                Make5RankModifier(nd, cb.bid, cb.cid, cb.cls, NextNode(ids),
                    (std::string(prefix) + " Mastery: Sustain").c_str(),
                    "Life on hit per rank.",
                    "loh", 0.8f,
                    { "Mastery","Sustain" });
                cb.add(nd, n_, cl);
            }
            {
                NodeDef nd{};
                Make5RankModifier(nd, cb.bid, cb.cid, cb.cls, NextNode(ids),
                    (std::string(prefix) + " Mastery: Focus").c_str(),
                    "Will on hit per rank.",
                    "woh", 0.6f,
                    { "Mastery","Sustain" });
                cb.add(nd, n_, cl);
            }
            {
                NodeDef nd{};
                Make5RankModifier(nd, cb.bid, cb.cid, cb.cls, NextNode(ids),
                    (std::string(prefix) + " Mastery: Guard").c_str(),
                    "Armor per rank.",
                    "armor.%", 1.2f,
                    { "Mastery","Armor" });
                cb.add(nd, n_, cl);
            }
        }

        void BuildCapstone(ClusterBuilder& cb, IdRanges& ids, BranchDef& /*br*/, ClusterDef& cl, const char* prefix) {
            // 1 ability (capstone) + 3 modifiers with heavier reqs
            {
                NodeDef nd{};
                auto nid = NextNode(ids);
                auto aid = NextAbility(ids);
                Make3RankAbility(nd, cb.bid, cb.cid, cb.cls, nid, aid,
                    (std::string(prefix) + " Apex").c_str(),
                    "Powerful capstone ability. Requires deeper class investment.",
                    { "Capstone","Ability" });
                // toughen requirements: resonance milestones
                nd.ranks[0].reqs.push_back({ ReqKind::ResonancePointsAtLeast, 10 });
                nd.ranks[1].reqs.push_back({ ReqKind::ResonancePointsAtLeast, 15 });
                nd.ranks[2].reqs.push_back({ ReqKind::ResonancePointsAtLeast, 20 });
                cb.add(nd, n_, cl);
            }
            {
                NodeDef nd{};
                Make5RankModifier(nd, cb.bid, cb.cid, cb.cls, NextNode(ids),
                    (std::string(prefix) + " Apex Temper").c_str(),
                    "All damage reduction per rank.",
                    "all.dr.%", 0.8f,
                    { "Capstone","DR" });
                // add extra resonance depth gate at rank 5
                nd.ranks[4].reqs.push_back({ ReqKind::ResonancePointsAtLeast, 25 });
                cb.add(nd, n_, cl);
            }
            {
                NodeDef nd{};
                Make5RankModifier(nd, cb.bid, cb.cid, cb.cls, NextNode(ids),
                    (std::string(prefix) + " Apex Focus").c_str(),
                    "All ability power per rank.",
                    "all.power.%", 1.4f,
                    { "Capstone","Power" });
                nd.ranks[4].reqs.push_back({ ReqKind::ResonancePointsAtLeast, 25 });
                cb.add(nd, n_, cl);
            }
            {
                NodeDef nd{};
                Make5RankModifier(nd, cb.bid, cb.cid, cb.cls, NextNode(ids),
                    (std::string(prefix) + " Apex Tempo").c_str(),
                    "Global haste per rank.",
                    "haste.%", 1.2f,
                    { "Capstone","Haste" });
                nd.ranks[4].reqs.push_back({ ReqKind::ResonancePointsAtLeast, 25 });
                cb.add(nd, n_, cl);
            }
        }

        // ---------- IDataSource impl ----------

        const std::vector<BranchDef>& branches() const override { return b_; }
        const std::vector<ClusterDef>& clusters() const override { return c_; }
        const std::vector<NodeDef>& nodes() const override { return n_; }

        std::optional<const BranchDef*> findBranch(BranchId id) const override {
            auto it = bm_.find(id.v);
            if (it == bm_.end()) return std::nullopt;
            return it->second;
        }
        std::optional<const ClusterDef*> findCluster(ClusterId id) const override {
            auto it = cm_.find(id.v);
            if (it == cm_.end()) return std::nullopt;
            return it->second;
        }
        std::optional<const NodeDef*> findNode(NodeId id) const override {
            auto it = nm_.find(id.v);
            if (it == nm_.end()) return std::nullopt;
            return it->second;
        }
    };
} // anonymous namespace

extern "C" RF::Ascension::IDataSource* RF_CreateInMemoryAscensionDS() {
    return new InMem();
}
