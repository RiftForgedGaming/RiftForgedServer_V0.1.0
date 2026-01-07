#pragma once
#include <cstdint>
#include <vector>
#include <string>
#include <span>
#include <string_view>

#include "include/RiftShared/StableId.hpp"
#include "include/RiftShared/Ascension/AscensionSave.hpp"
#include "include/RiftShared/Ascension/ProgressionSave.hpp"
#include "include/RiftShared/Ascension/AscensionTypes.hpp" 
#include "include/RiftShared/Abilities/IAbilityAccess.hpp"

namespace RF::AscensionGate {

    using RF::Ascension::Deny;
    using RF::Ascension::SpendResult;
    using RF::Ascension::Profile;
    using RF::Ascension::Unlocks;
    using RF::Ascension::NodeDef;
    using RF::Ascension::AscensionTreeDef;

    class AscensionGate final : public RF::IAbilityAccess {
    public:
        AscensionGate(
            RF::AscensionSave& ascSave,
            RF::RiftProgressionSave& progSave,
            const AscensionTreeDef& tree
        );

        // --- Node Investment Logic ---
        bool canUnlockNode(const std::string& nodeId) const;
        bool unlockNode(const std::string& nodeId);

        Deny canInvestSlot(uint16_t slot) const;
        SpendResult tryInvestSlot(uint16_t slot);

        // --- Resonance & Progression Queries ---
        SpendResult spendResonancePoints(uint16_t points);
        void updateResonanceLevel();
        bool canUnlockRiftSurge() const;

        uint16_t getAvailableResonancePoints() const;
        uint16_t getSpentResonancePoints() const;

        // --- Profile & Ability Mapping ---
        Unlocks computeLevelUnlocks(const std::string_view classTag) const;
        Profile buildProfile() const;
        bool isAbilityUnlocked(std::string_view abilityId) const;

        // IAbilityAccess Implementation
        RF::AbilityUsePolicy query(
            RF::EntityID caster,
            RF::AbilityID abilityId,
            std::string_view weaponClass,
            std::span<const std::uint32_t> tagHashes
        ) const noexcept override;

    private:
        RF::AscensionSave& ascensionSave_;
        RF::RiftProgressionSave& progSave_;
        const AscensionTreeDef& treeDef_;

        // --- Internal Helpers & Multiclass Offset Logic ---

        // Maps a local JSON slot (0-95) to the global persistent array (0-767)
        // Deterministic offset: (ClassId * 96) + localSlot
        uint16_t getGlobalSlotIndex(uint16_t localSlot) const;

        bool isNodeUnlocked(const std::string& nodeId) const;
        bool isNodeUnlocked(uint16_t slot) const;
        bool meetsPrerequisites(const std::string& nodeId) const;

        void applyNodeGrants(const NodeDef& node);
    };

} // namespace RF::AscensionGate