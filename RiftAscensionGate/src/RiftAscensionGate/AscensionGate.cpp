#include "include/RiftAscensionGate/AscensionGate.hpp"
#include <algorithm>

namespace RF::AscensionGate {

    // Constructor: Initializes the AscensionGate with the player's ascension and progression data
    AscensionGate::AscensionGate(RF::AscensionSave& ascSave, RF::RiftProgressionSave& progSave)
        : ascensionSave_(ascSave), progSave_(progSave)
    {
        // Load the ascension nodes from the class tree (example logic can be replaced with actual data)
        // ascensionNodes_ = LoadAscensionNodesFromFile("Solar");
    }

    // Check if a specific node is unlocked for the player
    bool AscensionGate::canUnlockNode(const std::string& nodeId) const {
        return isNodeUnlocked(nodeId) && meetsPrerequisites(nodeId);
    }

    // Spend the specified amount of resonance points
    SpendResult AscensionGate::spendResonancePoints(uint16_t points) {
        if (ascensionSave_.resonanceAvailable >= points) {
            ascensionSave_.resonanceAvailable -= points;
            ascensionSave_.resonanceSpent += points;
            updateResonanceLevel();
            return SpendResult::Success;
        }
        return SpendResult::NotEnoughPoints;
    }

    // Unlock the node for the player if all conditions are met
    bool AscensionGate::unlockNode(const std::string& nodeId) {
        if (canUnlockNode(nodeId)) {
            for (const auto& node : ascensionNodes_) {
                if (node.id == nodeId) {
                    if (spendResonancePoints(node.rp_cost).ok) {
                        applyNodeGrants(node);
                        return true;
                    }
                    break;
                }
            }
        }
        return false;
    }
    RF::AbilityUsePolicy RF::AscensionGate::AscensionGate::query(
        RF::EntityID /*caster*/,
        RF::AbilityID /*abilityId*/,
        std::string_view /*weaponClass*/,
        std::span<const std::uint32_t> /*tagHashes*/
    ) const noexcept
    {
        RF::AbilityUsePolicy p{};
        p.unlocked = true; // temporary “allow all” until your derived caches are in place
        return p;
    }

    // Update the player's resonance level based on spent points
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
        if (ascensionSave_.resonanceLevel >= 5) {
            unlocks.abilityIds.push_back("player/" + std::string(classTag) + "/L5_RiftSurge");
        }
        return unlocks;
    }

    Profile AscensionGate::buildProfile() const {
        Profile profile;
        profile.resonanceLevel = ascensionSave_.resonanceLevel;
        profile.classLevel = progSave_.coreClassLevel;
        return profile;
    }

    bool AscensionGate::isAbilityUnlocked(std::string_view abilityId) const {
        Profile profile = buildProfile();
        return std::find(profile.unlockedAbilities.begin(), profile.unlockedAbilities.end(), abilityId) != profile.unlockedAbilities.end();
    }

    bool AscensionGate::isNodeUnlocked(const std::string& nodeId) const {
        for (const auto& node : ascensionNodes_) {
            if (node.id == nodeId) {
                return ascensionSave_.nodeRanks[node.slot] > 0;
            }
        }
        return false;
    }

    bool AscensionGate::meetsPrerequisites(const std::string& nodeId) const {
        for (const auto& node : ascensionNodes_) {
            if (node.id == nodeId) {
                for (const auto& prereq_id : node.prereq_ids) {
                    if (!isNodeUnlocked(prereq_id)) {
                        return false;
                    }
                }
                return true;
            }
        }
        return false;
    }

    uint16_t AscensionGate::calculateRequiredLevel(const std::string& nodeId) const {
        for (const auto& node : ascensionNodes_) {
            if (node.id == nodeId) {
                return node.min_level;
            }
        }
        return 0;
    }

    void AscensionGate::applyNodeGrants(const Node& node) {
        for (const auto& grant : node.grants) {
            // Apply grants (e.g., unlock abilities, stat boosts)
        }
    }

    // ----------------------------
    // RP + node investment rules
    // ----------------------------
    Deny canInvestSlot(
        const RF::AscensionSave& save,
        const RF::RiftProgressionSave& prog,
        const RF::Ascension::AscensionTreeDef& tree,
        std::uint16_t slot
    ) {
        // Implement logic here
    }

    SpendResult tryInvestSlot(
        RF::AscensionSave& save,
        const RF::RiftProgressionSave& prog,
        const RF::Ascension::AscensionTreeDef& tree,
        std::uint16_t slot
    ) {
        // Implement logic here
    }

    // Optional for alpha: cheap respec (or keep it out entirely)
    Deny canRefundSlot(
        const RF::AscensionSave& save,
        const RF::Ascension::AscensionTreeDef& tree,
        std::uint16_t slot
    ) {
        // Implement logic here
    }

    SpendResult tryRefundSlot(
        RF::AscensionSave& save,
        const RF::Ascension::AscensionTreeDef& tree,
        std::uint16_t slot
    ) {
        // Implement logic here
    }

    // ----------------------------
    // Level -> automatic unlock rules
    // ----------------------------
    Unlocks computeLevelUnlocks(
        const RF::AscensionSave& save,
        const RF::RiftProgressionSave& prog,
        std::string_view classTag // "Solar" / "Rift"
    ) {
        Unlocks unlocks;
        // Implement logic here
        return unlocks;
    }

    // ----------------------------
    // Effective character picture (investment + level)
    // ----------------------------
    Profile buildProfile(
        const RF::AscensionSave& save,
        const RF::RiftProgressionSave& prog,
        const RF::Ascension::AscensionTreeDef& tree
    ) {
        Profile profile;
        // Implement logic here
        return profile;
    }

    // A lightweight check that Gameplay can call for “is ability allowed?”
    bool isAbilityUnlocked(
        const Profile& profile,
        std::string_view abilityId
    ) {
        // Implement logic here
    }

    // Define the static members in the .cpp file
    const SpendResult SpendResult::Success = { true, Deny::Ok, 0, 0 };
    const SpendResult SpendResult::NotEnoughPoints = { false, Deny::NotEnoughRP, 0, 0 };

} // namespace RF::AscensionGate
