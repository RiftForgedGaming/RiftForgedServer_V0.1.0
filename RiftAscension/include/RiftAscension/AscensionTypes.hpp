#pragma once
#include <string>
#include <vector>
#include <optional>
#include <cstdint>
#include "AscensionIds.hpp"
#include "AscensionEnums.hpp"

namespace RF::Ascension {

    struct Requirement {
        ReqKind kind{};
        int     i{};                // generic integer (level, depth, etc.)
        NodeId  other{};            // for HasNode
        ClassId cls{ ClassId::None }; // for class-gated reqs
        SpecId  spec{ SpecId::None }; // for spec-gated reqs
        std::string storyFlag;      // for StoryFlag
    };

    struct Cost {
        CostKind kind{ CostKind::ResonancePoint };
        int      amount{ 1 };
    };

    struct Effect {
        EffectKind kind{};
        AbilityId  ability{};     // for UnlockAbility / ModifyParam target
        std::string param;        // e.g., "burn.radius"
        float       delta{ 0.f };   // change applied
        bool        multiplicative{ false };
        // Passive stats/tags can use param like "RadiantDamage%" or "Tag:Radiant"
    };

    struct RankDef {
        std::vector<Requirement> reqs;
        std::vector<Cost>        costs;
        std::vector<Effect>      effects;
    };

    struct NodeDef {
        NodeId      id{};
        NodeKind    kind{ NodeKind::Ability };
        BranchId    branch{};
        std::optional<ClusterId> cluster;
        ClassId     ownedByClass{ ClassId::None }; // optional ownership/gating hint
        SpecId      ownedBySpec{ SpecId::None };

        std::string name;
        std::string shortDesc;

        int         maxRank{ 1 };
        std::vector<RankDef> ranks; // size == maxRank

        // UI hints
        std::vector<std::string> tags; // "Radiant","AoE","DoT","Surge"
    };

    struct ClusterDef {
        ClusterId id{};
        BranchId  branch{};
        std::string title;
        std::vector<NodeId> nodes; // ordered as shown
        // layoutHints could live here if needed
    };

    struct BranchDef {
        BranchId id{};
        std::string name;
        ClassId  classId{ ClassId::None }; // core branch OR none for spec-only branches
        SpecId   specId{ SpecId::None };   // specialization branch OR none
        std::vector<ClusterId> clusters;
        std::vector<NodeId>    sideNodes; // upgradeable sinks
    };
}
