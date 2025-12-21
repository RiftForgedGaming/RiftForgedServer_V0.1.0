// AscensionConfig.hpp
#pragma once
#include <cstdint>
#include "include/RiftShared/Ascension/AscensionEnums.hpp"   // for ClassId

namespace RF::Ascension {

    struct AccessRules {
        // Player state inputs (for filtering & gating)
        uint16_t resonanceLevel{ 0 };            // current RL of player
        ClassId  primaryClass{ ClassId::None };  // locked-in class (None pre-pick)

        // Config/policy knobs
        uint16_t multiclassResLevel{ 5 };       // RL at which multi-class unlocks
        bool     hideUngatedSpecBranches{ true };// hide spec-only branches until story gates
        bool     unlockAllAtRL5{ true };        // convenience policy; keep if you use it
    };

} // namespace RF::Ascension
