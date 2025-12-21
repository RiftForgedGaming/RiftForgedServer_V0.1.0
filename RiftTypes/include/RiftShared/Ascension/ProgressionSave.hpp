// RiftTypes/include/RiftShared/Ascension/RiftProgressionSave.hpp

#pragma once

#include <cstdint>
#include "Ascension.hpp"

namespace RF {

    // Persisted state for player class progression
    struct RiftProgressionSave {
        uint8_t coreClassLevel{ 1 };          // Core class level, starts at 1, caps at 40 (or more for overleveling)
        uint8_t specializationClassLevel{ 1 }; // Specialization class level, capped at 80 overall (core + specialization combined)

        uint8_t combatLevel{ 1 };             // Combat level that is affected by both core and specialization class levels
        uint16_t combatPoints{ 0 };           // Combat points (used for specific bonuses or unlocks)

        // This tracks overleveling beyond the normal caps (e.g., 99 in specific stats like OSRS combat)
        uint8_t overlevel{ 0 };               // Tracks overleveling of class beyond normal max (optional for specific progression models)

        // Max combat level 80, but some classes can overlevel in specific cases
        static constexpr uint8_t kMaxCombatLevel = 80;
        static constexpr uint8_t kMaxCoreClassLevel = 40;
        static constexpr uint8_t kMaxSpecializationClassLevel = 40;  // Reaches a total of 80
    };

} // namespace RF
