#pragma once
#include <unordered_map>
#include <unordered_set>
#include <string>
#include "AscensionIds.hpp"
#include "AscensionEnums.hpp"

namespace RF::Ascension {
    struct PlayerState {
        int resonanceAvailable{ 0 };
        int resonanceSpent{ 0 };

        // NEW: Resonance & primary class gating
        uint16_t resonanceLevel{ 0 };                   // set from your progression
        ClassId  primaryClass{ ClassId::None };         // None until first purchase

        int classLevel[4] = { 0,0,0,0 };
        int specLevel[4] = { 0,0,0,0 };

        std::unordered_set<std::string> storyFlags;
        std::unordered_map<NodeId, int> nodeRanks;

        int getClassLevel(ClassId c) const {
            const int i = static_cast<int>(c);
            return (i >= 0 && i < 4) ? classLevel[i] : 0;
        }
        int getSpecLevel(SpecId s) const {
            const int i = static_cast<int>(s);
            return (i >= 0 && i < 4) ? specLevel[i] : 0;
        }
        int getRank(NodeId n) const {
            auto it = nodeRanks.find(n); return it == nodeRanks.end() ? 0 : it->second;
        }
    };
}
