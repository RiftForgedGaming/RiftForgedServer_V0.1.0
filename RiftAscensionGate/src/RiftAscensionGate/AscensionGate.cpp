#include "include/RiftAscensionGate/AscensionGate.hpp"
#include "include/RiftShared/Ascension/Ascension.hpp"     // For RF::kMaxNodesPerTree
#include "include/RiftShared/Ascension/AscensionEval.hpp" // For EvaluateFullCharacter
#include <algorithm>

namespace RF::AscensionGate {

    AscensionGate::AscensionGate(RF::AscensionSave& ascSave, RF::RiftProgressionSave& progSave, const RF::Ascension::AscensionTreeDef& tree)
        : ascensionSave_(ascSave), progSave_(progSave), treeDef_(tree)
    {
    }

    uint16_t AscensionGate::getGlobalSlotIndex(uint16_t localSlot) const {
        // Maps a local JSON slot (0-95) to the global persistent array based on ClassId.
        return (static_cast<uint16_t>(treeDef_.cls) * RF::kMaxNodesPerTree) + localSlot;
    }

    bool AscensionGate::canUnlockNode(const std::string& nodeId) const {
        const uint32_t targetHash = RF::Fnv1a32(nodeId.c_str());
        for (uint16_t i = 0; i < RF::kMaxNodesPerTree; ++i) {
            if (treeDef_.hasNode[i]) {
                const auto& node = treeDef_.nodes[i];
                if (node.id_hash == targetHash) {
                    return canInvestSlot(node.slot) == Deny::Ok;
                }
            }
        }
        return false;
    }

    SpendResult AscensionGate::spendResonancePoints(uint16_t points) {
        if (ascensionSave_.resonanceAvailable >= points) {
            ascensionSave_.resonanceAvailable -= points;
            ascensionSave_.resonanceSpent += points;
            updateResonanceLevel();

            SpendResult res = SpendResult::Success;
            res.newAvailable = ascensionSave_.resonanceAvailable;
            res.newSpent = ascensionSave_.resonanceSpent;
            return res;
        }
        return SpendResult::NotEnoughPoints;
    }

    bool AscensionGate::unlockNode(const std::string& nodeId) {
        const uint32_t targetHash = RF::Fnv1a32(nodeId.c_str());

        for (uint16_t i = 0; i < RF::kMaxNodesPerTree; ++i) {
            if (treeDef_.hasNode[i]) {
                const auto& node = treeDef_.nodes[i];
                if (node.id_hash == targetHash) {
                    return tryInvestSlot(node.slot).ok;
                }
            }
        }
        return false;
    }

    RF::AbilityUsePolicy AscensionGate::query(
        RF::EntityID /*caster*/,
        RF::AbilityID abilityId,
        std::string_view /*weaponClass*/,
        std::span<const std::uint32_t> /*tagHashes*/
    ) const noexcept {
        RF::AbilityUsePolicy p{};
        p.unlocked = false;

        // Use the global profile to check ability access across all multiclassed trees
        Profile profile = buildProfile();

        for (const auto& abilityStr : profile.unlockedAbilities) {
            if (RF::Fnv1a32(abilityStr.c_str()) == abilityId) {
                p.unlocked = true;
                break;
            }
        }
        return p;
    }

    void AscensionGate::updateResonanceLevel() {
        ascensionSave_.resonanceLevel = ascensionSave_.resonanceSpent / 10;
    }

    bool AscensionGate::canUnlockRiftSurge() const {
        return ascensionSave_.resonanceLevel >= 5;
    }

    uint16_t AscensionGate::getAvailableResonancePoints() const {
        return ascensionSave_.resonanceAvailable;
    }

    uint16_t AscensionGate::getSpentResonancePoints() const {
        return ascensionSave_.resonanceSpent;
    }

    Unlocks AscensionGate::computeLevelUnlocks(const std::string_view classTag) const {
        Unlocks unlocks;
        if (canUnlockRiftSurge()) {
            unlocks.abilityIds.push_back("player/" + std::string(classTag) + "/L5_RiftSurge");
        }
        return unlocks;
    }

    Profile AscensionGate::buildProfile() const {
        // Forward-thinking: Pass the current treeDef_ as the primary tree context.
        // In a full multiclass implementation, this would pass all loaded tree definitions.
        std::vector<RF::Ascension::AscensionTreeDef> contextTrees = { treeDef_ };

        return RF::Ascension::EvaluateFullCharacter(ascensionSave_, progSave_, contextTrees);
    }

    bool AscensionGate::isAbilityUnlocked(std::string_view abilityId) const {
        Profile profile = buildProfile();
        return std::find(profile.unlockedAbilities.begin(), profile.unlockedAbilities.end(), abilityId) != profile.unlockedAbilities.end();
    }

    bool AscensionGate::isNodeUnlocked(const std::string& nodeId) const {
        const uint32_t targetHash = RF::Fnv1a32(nodeId.c_str());
        for (uint16_t i = 0; i < RF::kMaxNodesPerTree; ++i) {
            if (treeDef_.hasNode[i] && treeDef_.nodes[i].id_hash == targetHash) {
                return isNodeUnlocked(i);
            }
        }
        return false;
    }

    bool AscensionGate::isNodeUnlocked(uint16_t slot) const {
        uint16_t globalIdx = getGlobalSlotIndex(slot);
        if (globalIdx >= ascensionSave_.nodeRanks.size()) return false;
        return ascensionSave_.nodeRanks[globalIdx] > 0;
    }

    bool AscensionGate::meetsPrerequisites(const std::string& nodeId) const {
        const uint32_t targetHash = RF::Fnv1a32(nodeId.c_str());
        for (uint16_t i = 0; i < RF::kMaxNodesPerTree; ++i) {
            if (treeDef_.hasNode[i] && treeDef_.nodes[i].id_hash == targetHash) {
                for (auto prereq_slot : treeDef_.nodes[i].prereqSlots) {
                    if (!isNodeUnlocked(prereq_slot)) return false;
                }
                return true;
            }
        }
        return false;
    }

    void AscensionGate::applyNodeGrants(const NodeDef& /*node*/) {
        // Deterministic side-effects (logging, achievements, etc.)
    }

    Deny AscensionGate::canInvestSlot(uint16_t slot) const {
        if (slot >= treeDef_.nodes.size()) return Deny::InvalidSlot;
        if (!treeDef_.hasNode[slot])       return Deny::InvalidSlot;

        const auto& node = treeDef_.nodes[slot];

        // 1. Level Check
        if (progSave_.coreClassLevel < node.minLevel) return Deny::LevelTooLow;

        // 2. Resource Check
        if (ascensionSave_.resonanceAvailable < node.rpCost) return Deny::NotEnoughRP;

        // 3. Global Spending Cap (Shared across all multiclass trees)
        if (ascensionSave_.resonanceSpent >= 96) return Deny::NotEnoughRP;

        // 4. Ownership Check (Global Offset aware)
        if (isNodeUnlocked(slot)) return Deny::AlreadyOwned;

        // 5. Prerequisite Pathing Check (Global Offset aware)
        for (uint16_t p_slot : node.prereqSlots) {
            if (!isNodeUnlocked(p_slot)) {
                return Deny::MissingPrereq;
            }
        }

        return Deny::Ok;
    }

    SpendResult AscensionGate::tryInvestSlot(uint16_t slot) {
        Deny denyReason = canInvestSlot(slot);
        if (denyReason != Deny::Ok) {
            SpendResult fail = SpendResult::NotEnoughPoints;
            fail.ok = false;
            fail.deny = denyReason;
            return fail;
        }

        const auto& node = treeDef_.nodes[slot];
        auto res = spendResonancePoints(static_cast<uint16_t>(node.rpCost));
        if (res.ok) {
            // Commit purchase to the class-offset index in global persistence
            ascensionSave_.nodeRanks[getGlobalSlotIndex(slot)] = 1;
            applyNodeGrants(node);
        }
        return res;
    }

} // namespace RF::AscensionGate