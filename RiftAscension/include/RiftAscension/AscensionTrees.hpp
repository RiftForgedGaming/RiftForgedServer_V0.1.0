#pragma once
#include "AscensionEnums.hpp"
#include "AscensionIds.hpp"
#include "AscensionTypes.hpp"
#include "IDataSource.hpp"
#include "PlayerState.hpp"
#include "AscensionConfig.hpp"

namespace RF::Ascension {

    // Builds a static datasource containing all four class branches (Solar/Frost/Verdant/Rift).
    // Lifetime: process-static inside the library; returned reference is stable.
    const IDataSource& GetDefaultClassTrees();

    // Gate: can this player *see/use* branches for `cls` given current resonance & owned classes?
    // pcClassLevels: array[4] of class levels (Solar..Rift)
    bool CanAccessClass(ClassId cls,
        uint16_t resonanceLevel,
        const int pcClassLevels[4],
        const AccessRules& rules);

    // Helper to filter branches for UI (TreeVM build step).
    // Returns true if the branch should be included for the player.
    bool BranchAccessibleForPlayer(const BranchDef& branch,
        uint16_t resonanceLevel,
        const int pcClassLevels[4],
        const AccessRules& rules);
}
