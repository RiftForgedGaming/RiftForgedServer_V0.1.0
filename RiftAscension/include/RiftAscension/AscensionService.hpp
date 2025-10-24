#pragma once
#include <cstdint>
#include "AscensionConfig.hpp"   // defines AccessRules
#include "PlayerState.hpp"
#include "ViewModel.hpp"
#include "IDataSource.hpp"

namespace RF::Ascension {

    struct RankResult {
        bool ok{ false };
        std::string reason; // why false if not ok
        NodeVM updatedNode; // fresh snapshot of that node
        int    resonanceAvailable{ 0 };
        int    resonanceSpent{ 0 };
    };

    class AscensionService {
    public:
        explicit AscensionService(const IDataSource& ds);

        // Build a full view-model for UI
        TreeVM BuildTreeVM(const PlayerState& ps) const;

        // Core check
        bool CanIncreaseRank(const PlayerState& ps, const NodeDef& nd, std::string* outWhy = nullptr) const;

        // Apply purchase (assumes server authoritative; txn wraps this)
        RankResult IncreaseRank(PlayerState& ps, NodeId node) const;
        TreeVM BuildTreeVM_Filtered(const PlayerState& ps, const AccessRules& ar) const;

        bool CanDecreaseRank(const PlayerState& ps, const NodeDef& nd, std::string* why = nullptr) const;
        RankResult DecreaseRank(PlayerState& ps, NodeId node) const;
    private:
        const IDataSource& ds_;
        // In AscensionService class:

        bool requirementsMet(const PlayerState&, const Requirement&, const NodeDef&) const;
        int  costResonanceForNextRank(const NodeDef&, int currentRank) const;
        NodeVM makeNodeVM(const PlayerState&, const NodeDef&) const;
        BranchVM makeBranchVM(const PlayerState&, const BranchDef&) const;
        ClusterVM makeClusterVM(const PlayerState&, const ClusterDef&) const;
        // (Effect formatting helpers)

    };
}
