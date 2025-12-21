// AscensionCalcs.hpp
#pragma once

#include <string>
#include <vector>

#include "include/RiftShared/Entity.hpp"              // Progression, AscensionComponent
#include "include/RiftShared/Ascension/AscensionTypes.hpp"   // NodeDef, AscensionTreeDef, etc.

namespace RF::Calcs::Ascension {

    struct SpendReason {
        enum Code {
            Ok = 0,
            NotEnoughRP,
            BelowMinLevel,
            PrereqMissing,
            ClassLocked,     // also used for invalid slot / already purchased for now
        } code{ Ok };
    };

    struct SpendResult {
        bool                     nodeRankIncreased{ false };
        uint16_t                 nodeSlot{ 0 };
        uint16_t                 newRank{ 0 };
        std::vector<std::string> unlockedAbilities;
    };

    // “Can I buy this node?”
    bool CanSpendNode(
        const RF::AscensionComponent& asc,
        const RF::Progression& prog,
        const RF::Ascension::NodeDef& node,
        SpendReason& outReason
    );

    // Mutates asc + prog if legal, fills result.
    // nodeSlot must correspond to node.slot (caller enforces).
    bool SpendNode(
        RF::AscensionComponent& asc,
        RF::Progression& prog,
        const RF::Ascension::NodeDef& node,
        uint16_t                      nodeSlot,
        SpendResult& out
    );

    // Aggregated result of a whole tree for gameplay.
    struct AscensionProfile {
        float  solarScalarMul{ 1.0f };
        float  shockScalarMul{ 1.0f };
        float  globalCritBonus{ 0.0f };
        float  kineticAttackSpeedMul{ 1.0f };

        // … extend with buff / per-ability data as needed
        std::vector<std::string> unlockedAbilities;
    };

    AscensionProfile BuildProfile(
        const RF::AscensionComponent& asc,
        const RF::Progression& prog,
        const RF::Ascension::AscensionTreeDef& tree
    );

    // Convenience: pick the correct class tree and build the profile
    AscensionProfile BuildProfileForClass(
        const RF::AscensionComponent& asc,
        const RF::Progression& prog,
        RF::Ascension::ClassId        cls
    );

} // namespace RF::Calcs::Ascension
