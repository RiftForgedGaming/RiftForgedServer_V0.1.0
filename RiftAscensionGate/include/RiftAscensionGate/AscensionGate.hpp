    // File: RiftAscensionGate/include/RiftAscensionGate/AscensionGate.hpp

    #pragma once
    #include <cstdint>
    #include <vector>
    #include <string>
    #include <span>

    #include <unordered_map>
    #include "include/RiftShared/Ascension/AscensionSave.hpp"
    #include "include/RiftShared/Ascension/ProgressionSave.hpp"
    #include "include/RiftShared/Ascension/AscensionTypes.hpp"
    #include "include/RiftShared/Abilities/IAbilityAccess.hpp"

    #include "Types.hpp"

    namespace RF::AscensionGate {
        // AscensionGate class that handles node progression, resonance points and unlocking abilities
        class AscensionGate final : public RF::IAbilityAccess {
        public:
            AscensionGate(RF::AscensionSave& ascSave, RF::RiftProgressionSave& progSave);

            // Check if the player can unlock a specific node based on their progression
            bool canUnlockNode(const std::string& nodeId) const;

            // Unlock a specific node if the player meets the requirements
            bool unlockNode(const std::string& nodeId);

            // Spend resonance points to unlock a node
            SpendResult spendResonancePoints(uint16_t points);

            // Update resonance level based on spent points
            void updateResonanceLevel();

            // Check if the player can unlock RiftSurge (at level 5)
            bool canUnlockRiftSurge() const;

            // Get player's current available and spent resonance points
            uint16_t getAvailableResonancePoints() const;
            uint16_t getSpentResonancePoints() const;

            // Compute the level-based automatic unlocks (like RiftSurge, abilities, etc.)
            Unlocks computeLevelUnlocks(const std::string_view classTag) const;

            // Build the player’s profile based on ascension and progression save data
            Profile buildProfile() const;

            // Check if a specific ability is unlocked for the player (based on progression and investment)
            bool isAbilityUnlocked(std::string_view abilityId) const;

            RF::AbilityUsePolicy query(
                RF::EntityID caster,
                RF::AbilityID abilityId,
                std::string_view weaponClass,
                std::span<const std::uint32_t> tagHashes
            ) const noexcept override;

        private:
            RF::AscensionSave& ascensionSave_; // Reference to the player's ascension save data
            RF::RiftProgressionSave& progSave_; // Reference to the player's progression save data
            std::vector<Node> ascensionNodes_;  // List of all ascension nodes, loaded from the tree data

            // Helper method to check if a node is unlocked
            bool isNodeUnlocked(const std::string& nodeId) const;

            // Helper method to check if the player meets all prerequisites to unlock a node
            bool meetsPrerequisites(const std::string& nodeId) const;

            // Calculate the required level for a specific node
            uint16_t calculateRequiredLevel(const std::string& nodeId) const;

            // Helper method to apply grants from a node (e.g., ability unlocks, stat boosts)
            void applyNodeGrants(const Node& node);
        };

        // ----------------------------
        // RP + node investment rules
        // ----------------------------
        Deny canInvestSlot(
            const RF::AscensionSave& save,
            const RF::RiftProgressionSave& prog,
            const RF::Ascension::AscensionTreeDef& tree,
            std::uint16_t slot
        );

        SpendResult tryInvestSlot(
            RF::AscensionSave& save,
            const RF::RiftProgressionSave& prog,
            const RF::Ascension::AscensionTreeDef& tree,
            std::uint16_t slot
        );

        // Optional for alpha: cheap respec (or keep it out entirely)
        Deny canRefundSlot(
            const RF::AscensionSave& save,
            const RF::Ascension::AscensionTreeDef& tree,
            std::uint16_t slot
        );

        SpendResult tryRefundSlot(
            RF::AscensionSave& save,
            const RF::Ascension::AscensionTreeDef& tree,
            std::uint16_t slot
        );

        // ----------------------------
        // Level -> automatic unlock rules
        // ----------------------------
        Unlocks computeLevelUnlocks(
            const RF::AscensionSave& save,
            const RF::RiftProgressionSave& prog,
            std::string_view classTag // "Solar" / "Rift"
        );

        // ----------------------------
        // Effective character picture (investment + level)
        // ----------------------------
        Profile buildProfile(
            const RF::AscensionSave& save,
            const RF::RiftProgressionSave& prog,
            const RF::Ascension::AscensionTreeDef& tree
        );

        // A lightweight check that Gameplay can call for “is ability allowed?”
        bool isAbilityUnlocked(
            const Profile& profile,
            std::string_view abilityId
        );
    } // namespace RF::AscensionGate
