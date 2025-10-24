// item_types.hpp
#pragma once
#include <cstdint>
#include <string>
#include <array>

namespace RF::Inv {

    using ItemId = uint64_t;   // runtime/instance id
    using ItemDefId = uint32_t;   // static definition id
    using CharacterId = uint64_t;
    using AccountId = uint64_t;

    enum class Rarity : uint8_t { Common = 0, Uncommon = 1, Rare = 2, Epic = 3, Legendary = 4 };

    enum class ItemCategory : uint8_t {
        Unknown = 0,
        Armor,          // contributes flat stats and occupies an armor slot
        Weapon,         // weapon; can be placed in weapon sets
        Consumable,     // e.g. potions
        Cosmetic        // visuals only
    };

    enum class Slot : uint8_t {
        None = 0,
        Head, Chest, Legs, Arms, Hands, Feet,
        Accessory1, Accessory2,
        // NOTE: weapon slots are handled by weapon sets / loadouts
        COUNT
    };

    enum class WeaponHand : uint8_t { Main = 0, Off = 1 };
    enum class WeaponClass : uint8_t { Generic = 0, Melee, Bow, Crossbow, Gun, Staff };
    enum class ConsumableKind : uint8_t { Generic = 0, PotionHP, PotionWill };
    enum class CosmeticTier : uint8_t { Regular = 0, Rare = 1, FounderOnly = 2 };

    // Cosmetic equip slots (separate from functional armor)
    enum class CosmeticSlot : uint8_t { Outfit = 0, Head = 1, Back = 2, WeaponSkin = 3, COUNT };

    struct CoreStats {
        float hp = 0.f;
        float will = 0.f;
        float power = 0.f;   // primary damage scaler
        float defense = 0.f;
        float haste = 0.f;   // atk/cast speed
    };

    struct Roll {
        uint16_t stat;   // opaque index into stat table (expand later)
        float    value;
    };

} // namespace RF::Inv
