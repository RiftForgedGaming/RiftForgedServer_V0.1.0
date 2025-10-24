// item_defs.hpp
#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "item_types.hpp"

namespace RF::Inv {

    // Static data, loaded later from JSON/db. For alpha we keep it simple.
    struct ItemDef {
        ItemDefId     id{};
        std::string   name;
        ItemCategory  category{ ItemCategory::Unknown };
        Rarity        rarity{ Rarity::Common };

        // Armor
        Slot          armorSlot{ Slot::None };
        CoreStats     flat;          // armor/weapon flats if any

        // Weapon
        WeaponClass   weaponClass{ WeaponClass::Generic };
        bool          twoHanded{ false };

        // Consumable
        ConsumableKind consumableKind{ ConsumableKind::Generic };
        float          hpAmount{ 0.f };
        float          willAmount{ 0.f };

        // Cosmetic
        CosmeticTier   cosmeticTier{ CosmeticTier::Regular };
        std::string    cosmeticTag; // e.g. "FoundersCape", "VoidFlame"

		// Will-related
        bool        isWillStarter{ false };
        float       willPowerScalar{ 1.0f };
        float       willSpeedScalar{ 1.0f };
        float       willStabilityScalar{ 1.0f };
        uint32_t    builtinEffectId{ 0 };     // e.g., hash("E:WILLFUL_SURGE")
        std::string shellId;                  // e.g., "W:SwordShell" (data key)
    };

} // namespace RF::Inv
