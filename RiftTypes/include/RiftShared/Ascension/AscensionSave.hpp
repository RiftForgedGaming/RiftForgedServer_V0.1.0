// RiftTypes/include/RiftShared/Ascension/AscensionSave.hpp

#pragma once

#include <cstdint>
#include <unordered_map>
#include "Ascension.hpp"

#include <array>

namespace RF {

    // Persisted state for player progression (stored in database, etc.)
    struct AscensionSave {
        uint8_t primaryClass{ 0 };              // The player's primary class, starts at 0
        uint16_t resonanceLevel{ 1 };           // The player's resonance level (progression tier)
        uint16_t resonanceAvailable{ 0 };       // Points available for spending
        uint16_t resonanceSpent{ 0 };           // Points spent in the tree

        static constexpr uint16_t kNodeCount = RF::kAscensionNodeCount;  // Total node count for progression

        // Replace raw array with std::array
        std::array<uint8_t, kNodeCount> nodeRanks{};  // Node ranks (0 = uninvested, 1 = invested, etc.)
    };

} // namespace RF
