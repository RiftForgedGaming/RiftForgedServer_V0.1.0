#pragma once
#include <string>
#include <vector>
#include "AscensionIds.hpp"
#include "AscensionEnums.hpp"

namespace RF::Ascension {
    struct ReqVM { std::string text; bool met{ false }; };

    struct EffectVM {
        std::string text;       // human-readable summary
        std::string delta;      // “+10% → +15%”
    };

    struct NodeVM {
        NodeId      id{};
        std::string name;
        NodeKind    kind{};
        int         rank{ 0 };
        int         maxRank{ 0 };
        bool        canIncrease{ false };
        int         nextCostRP{ 0 };           // resonance point cost for next rank
        std::vector<ReqVM>   reqs;
        std::vector<EffectVM> effectsNow;
        std::vector<EffectVM> effectsNext;
        std::vector<std::string> tags;
    };

    struct ClusterVM {
        ClusterId id{};
        std::string title;
        std::vector<NodeVM> nodes;
    };

    struct BranchVM {
        BranchId id{};
        std::string name;
        bool unlocked{ true };  // for specs before story unlocks
        std::vector<ClusterVM> clusters;
        std::vector<NodeVM>    sideNodes;
    };

    struct TreeVM {
        std::vector<BranchVM> branches;
        int resonanceAvailable{ 0 };
        int resonanceSpent{ 0 };
    };
}
