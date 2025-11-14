#include "pch.h"
#include "../include/RiftAscension/AscensionService.hpp"
#include "../include/RiftAscension/AscensionTrees.hpp" // for BranchAccessibleForPlayer
#include "../include/RiftAscension/AscensionConfig.hpp"

#include <algorithm>
#include <sstream>

using namespace RF::Ascension;

AscensionService::AscensionService(const IDataSource& ds) : ds_(ds) {}

static std::string className(ClassId c) {
    switch (c) {
    case ClassId::Solar: return "Solar";
    case ClassId::Frost: return "Frost";
    case ClassId::Verdant: return "Verdant";
    case ClassId::Rift: return "Rift";
    default: return "None";
    }
}
static std::string specName(SpecId s) {
    switch (s) {
    case SpecId::Threnody: return "Threnody";
    case SpecId::Tenebris: return "Tenebris";
    case SpecId::Celestia: return "Celestia";
    case SpecId::Chimera:  return "Chimera";
    default: return "None";
    }
}

bool AscensionService::requirementsMet(const PlayerState& ps, const Requirement& r, const NodeDef& nd) const {
    switch (r.kind) {
    case ReqKind::ClassLevelAtLeast: {
        auto lvl = ps.getClassLevel(r.cls != ClassId::None ? r.cls : nd.ownedByClass);
        return lvl >= r.i;
    }
    case ReqKind::SpecLevelAtLeast: {
        auto lvl = ps.getSpecLevel(r.spec != SpecId::None ? r.spec : nd.ownedBySpec);
        return lvl >= r.i;
    }
    case ReqKind::HasNode: {
        return ps.getRank(r.other) > 0;
    }
    case ReqKind::StoryFlag: {
        return ps.storyFlags.count(r.storyFlag) > 0;
    }
    case ReqKind::ResonancePointsAtLeast: {
        return (ps.resonanceAvailable + ps.resonanceSpent) >= r.i;
    }
    case ReqKind::InBranchDepthAtLeast: {
        // crude: count owned ranks in same branch
        // (optimize later with precomputed branch depth)
        int depth = 0;
        for (auto& kv : ps.nodeRanks) {
            auto ndOpt = ds_.findNode(kv.first);
            if (ndOpt && (ndOpt.value())->branch == nd.branch) depth += kv.second;
        }
        return depth >= r.i;
    }
    default: return true;
    }
}

int AscensionService::costResonanceForNextRank(const NodeDef& nd, int currentRank) const {
    if (currentRank >= nd.maxRank) return 0;
    const auto& rank = nd.ranks[currentRank]; // next rank is [currentRank]
    int rp = 0;
    for (auto& c : rank.costs) if (c.kind == CostKind::ResonancePoint) rp += c.amount;
    return rp;
}

NodeVM AscensionService::makeNodeVM(const PlayerState& ps, const NodeDef& nd) const {
    NodeVM vm;
    vm.id = nd.id;
    vm.name = nd.name;
    vm.kind = nd.kind;
    vm.tags = nd.tags;
    vm.maxRank = nd.maxRank;

    const int cur = ps.getRank(nd.id);
    vm.rank = cur;

    // Requirements for NEXT rank
    if (cur < nd.maxRank) {
        const auto& next = nd.ranks[cur];
        vm.nextCostRP = costResonanceForNextRank(nd, cur);
        bool allMet = true;
        for (auto& rq : next.reqs) {
            bool met = requirementsMet(ps, rq, nd);
            allMet = allMet && met;

            // format text
            std::ostringstream os;
            switch (rq.kind) {
            case ReqKind::ClassLevelAtLeast:
                os << className(rq.cls != ClassId::None ? rq.cls : nd.ownedByClass) << " Level " << rq.i;
                break;
            case ReqKind::SpecLevelAtLeast:
                os << specName(rq.spec != SpecId::None ? rq.spec : nd.ownedBySpec) << " Level " << rq.i;
                break;
            case ReqKind::HasNode:
                os << "Requires node #" << rq.other.v;
                break;
            case ReqKind::StoryFlag:
                os << "Story: " << rq.storyFlag;
                break;
            case ReqKind::ResonancePointsAtLeast:
                os << "Resonance ≥ " << rq.i;
                break;
            case ReqKind::InBranchDepthAtLeast:
                os << "Branch depth ≥ " << rq.i;
                break;
            }
            vm.reqs.push_back({ os.str(), met });
        }
        vm.canIncrease = allMet && (ps.resonanceAvailable >= vm.nextCostRP);
    }
    else {
        vm.nextCostRP = 0;
        vm.canIncrease = false;
    }

    // Effect summaries (now/next) — keep minimal; can enrich later
    // (You can map Effect -> text like "Solar Burst: +10% burn radius")
    return vm;
}

ClusterVM AscensionService::makeClusterVM(const PlayerState& ps, const ClusterDef& cd) const {
    ClusterVM vm{ cd.id, cd.title, {} };
    for (auto nid : cd.nodes) {
        auto o = ds_.findNode(nid);
        if (o) vm.nodes.push_back(makeNodeVM(ps, *o.value()));
    }
    return vm;
}

BranchVM AscensionService::makeBranchVM(const PlayerState& ps, const BranchDef& bd) const {
    BranchVM vm;
    vm.id = bd.id;
    vm.name = bd.name;
    vm.unlocked = true; // later: compute via story/spec gates
    for (auto cid : bd.clusters) {
        auto co = ds_.findCluster(cid);
        if (co) vm.clusters.push_back(makeClusterVM(ps, *co.value()));
    }
    for (auto nid : bd.sideNodes) {
        auto no = ds_.findNode(nid);
        if (no) vm.sideNodes.push_back(makeNodeVM(ps, *no.value()));
    }
    return vm;
}

TreeVM AscensionService::BuildTreeVM(const PlayerState& ps) const {
    TreeVM vm;
    vm.resonanceAvailable = ps.resonanceAvailable;
    vm.resonanceSpent = ps.resonanceSpent;
    for (auto& b : ds_.branches()) vm.branches.push_back(makeBranchVM(ps, b));
    return vm;
}

bool AscensionService::CanIncreaseRank(const PlayerState& ps, const NodeDef& nd, std::string* why) const {
    // ---- Multiclass gate:
    // If this node belongs to a core class, and player is below RL10,
    // they may only spend in their primary class; if they have none yet,
    // the first spend can be in any one class (locks it in).
    if (nd.ownedByClass != ClassId::None) {
        const bool allUnlocked = (ps.resonanceLevel >= 10);
        if (!allUnlocked && ps.primaryClass != ClassId::None && nd.ownedByClass != ps.primaryClass) {
            if (why) *why = "Locked until Resonance 10";
            return false;
        }
    }
    // ---- Usual checks:
    const int cur = ps.getRank(nd.id);
    if (cur >= nd.maxRank) { if (why) *why = "Already at max rank"; return false; }
    const auto& next = nd.ranks[cur];
    for (auto& rq : next.reqs) {
        if (!requirementsMet(ps, rq, nd)) { if (why) *why = "Requirement not met"; return false; }
    }
    const int rp = costResonanceForNextRank(nd, cur);
    if (ps.resonanceAvailable < rp) { if (why) *why = "Not enough Resonance"; return false; }
    return true;
}

RankResult AscensionService::IncreaseRank(PlayerState& ps, NodeId node) const {
    RankResult rr{};
    auto ndOpt = ds_.findNode(node);
    if (!ndOpt) { rr.ok = false; rr.reason = "Unknown node"; return rr; }
    const NodeDef& nd = *ndOpt.value();

    std::string why;
    if (!CanIncreaseRank(ps, nd, &why)) { rr.ok = false; rr.reason = why; return rr; }

    // NEW: lock primary class on first purchase if below RL10 and classed node
    if (ps.resonanceLevel < 10 && ps.primaryClass == ClassId::None && nd.ownedByClass != ClassId::None) {
        ps.primaryClass = nd.ownedByClass;
    }

    const int cur = ps.getRank(node);
    const int cost = costResonanceForNextRank(nd, cur);

    ps.nodeRanks[node] = cur + 1;
    ps.resonanceAvailable -= cost;
    ps.resonanceSpent += cost;

    rr.ok = true;
    rr.updatedNode = makeNodeVM(ps, nd);
    rr.resonanceAvailable = ps.resonanceAvailable;
    rr.resonanceSpent = ps.resonanceSpent;
    return rr;
}

TreeVM AscensionService::BuildTreeVM_Filtered(const PlayerState& ps, const AccessRules& ar) const {
    TreeVM vm;
    vm.resonanceAvailable = ps.resonanceAvailable;
    vm.resonanceSpent = ps.resonanceSpent;

    const bool allUnlocked = (ar.unlockAllAtRL10 && ar.resonanceLevel >= 10);

    for (const auto& b : ds_.branches()) {
        const bool visible =
            allUnlocked
            || (ar.primaryClass == ClassId::None)               // pre-pick: show all to let player choose
            || (b.classId == ar.primaryClass);                  // only primary branch visible before RL10

        if (!visible) continue;

        vm.branches.push_back(makeBranchVM(ps, b));
        vm.branches.back().unlocked = allUnlocked || (ar.primaryClass == ClassId::None) || (b.classId == ar.primaryClass);
    }
    return vm;
}

bool AscensionService::CanDecreaseRank(const PlayerState& ps, const NodeDef& nd, std::string* why) const {
    const int cur = ps.getRank(nd.id);
    if (cur <= 0) { if (why) *why = "Rank is already 0"; return false; }

    // If dropping from 1->0, ensure no other node requires this node (HasNode) and is currently owned.
    if (cur == 1) {
        for (const auto& other : ds_.nodes()) {
            if (other.id.v == nd.id.v) continue;
            if (ps.getRank(other.id) <= 0) continue;
            for (const auto& rk : other.ranks) {
                for (const auto& rq : rk.reqs) {
                    if (rq.kind == ReqKind::HasNode && rq.other.v == nd.id.v) {
                        if (why) *why = "Another node depends on this one";
                        return false;
                    }
                }
            }
        }
    }
    return true;
}

RankResult AscensionService::DecreaseRank(PlayerState& ps, NodeId node) const {
    RankResult rr{};
    auto ndOpt = ds_.findNode(node);
    if (!ndOpt) { rr.ok = false; rr.reason = "Unknown node"; return rr; }
    const NodeDef& nd = *ndOpt.value();

    std::string why;
    if (!CanDecreaseRank(ps, nd, &why)) { rr.ok = false; rr.reason = why; return rr; }

    const int cur = ps.getRank(node);
    // refund cost of the rank we are removing (the *last* purchased rank)
    const int refund = (cur > 0) ? costResonanceForNextRank(nd, cur - 1) : 0;

    // apply
    if (cur <= 1) ps.nodeRanks.erase(node);
    else          ps.nodeRanks[node] = cur - 1;

    ps.resonanceAvailable += refund;
    ps.resonanceSpent = std::max(0, ps.resonanceSpent - refund);

    rr.ok = true;
    rr.updatedNode = makeNodeVM(ps, nd);
    rr.resonanceAvailable = ps.resonanceAvailable;
    rr.resonanceSpent = ps.resonanceSpent;
    return rr;
}
