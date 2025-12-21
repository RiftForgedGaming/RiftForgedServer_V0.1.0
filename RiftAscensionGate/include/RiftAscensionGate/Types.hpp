// File: RiftAscensionGate/include/RiftAscensionGate/Types.hpp
#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace RF::AscensionGate {

    // Deny enum represents possible rejection reasons during progression or investment
    enum class Deny : std::uint8_t {
        Ok = 0,
        InvalidSlot,
        AlreadyOwned,
        NotEnoughRP,
        LevelTooLow,
        MissingPrereq,
        WrongClassTree,
        TreeMismatch,
        None // Added for handling no valid slot
    };

    // SpendResult contains the result of spending or investing resonance points
    struct SpendResult {
        bool ok{ false };
        Deny deny{ Deny::Ok };
        std::uint16_t newAvailable{ 0 };
        std::uint16_t newSpent{ 0 };

        // Declare static members only
        static const SpendResult Success;
        static const SpendResult NotEnoughPoints;
    };

    // Unlocks defines abilities and modifiers that have been unlocked for the player
    struct Unlocks {
        std::vector<std::string> abilityIds;   // Canonical ability IDs like "player/solar/L5_Solar_Flare"
        std::vector<std::string> groupIds;     // Optional: ability group unlock entries
    };

    // AbilityMods defines modifier values for individual abilities
    struct AbilityMods {
        float scalarMul = 1.0f;         // Modifier for scalar damage multiplier
        float critBonusAdd = 0.0f;      // Bonus to critical hit chance
        float consumeMul = 1.0f;        // Multiplier for consumption-based effects
        float gcdReductionPct = 0.0f;   // Global cooldown reduction percentage
        float aoeRadiusMul = 1.0f;      // AOE radius modifier
        float dotDurationMul = 1.0f;    // Duration modifier for damage over time (DOT) effects
    };

    // Profile represents the player's stat picture, including abilities, modifiers, and unlocks
    struct Profile {
        // Class-wide and global modifiers
        float classScalarMul = 1.0f;
        float classCritChanceBonus = 0.0f;
        float willRegenMul = 1.0f;

        // Common effect modifiers
        float aoeRadiusMul = 1.0f;
        float aoeScalarMul = 1.0f;
        float dotDurationMul = 1.0f;
        float dotScalarMul = 1.0f;
        float penetrationBonus = 0.0f;
        float kineticAttackSpeedMul = 1.0f;
        float castSpeedMul = 1.0f;

        float buffDurationMul = 1.0f;
        float buffDamageMulBonus = 0.0f;

        // Overrides per ability (stored as a list of per-ability modifiers)
        struct PerAbility {
            std::string abilityId;    // ID of the ability
            AbilityMods mods;         // Mods for that specific ability
        };

        std::vector<PerAbility> perAbility;  // List of per-ability overrides

        Unlocks unlocks;  // All unlocked abilities and other unlockable items

        // Add resonanceLevel and classLevel
        uint16_t resonanceLevel{ 1 }; // Player's resonance level
        uint16_t classLevel{ 1 };     // Player's class level
        std::vector<std::string> unlockedAbilities; // List of unlocked abilities
    };

    // Node represents a single ascension node and its associated properties
    struct Node {
        std::string id;               // Node identifier (e.g., "rift_start_identity")
        uint16_t rp_cost{ 0 };         // Cost in resonance points to unlock this node
        uint16_t min_level{ 1 };       // Minimum level to unlock this node
        uint16_t slot{ 0 };            // Added slot to track the node's position
        std::vector<std::string> prereq_ids; // List of prerequisite node IDs
        std::vector<uint16_t> prereq_slots; // List of prerequisite node slots
        std::unordered_map<std::string, float> grants; // Grants (abilities, stat boosts, etc.)
    };

} // namespace RF::AscensionGate
