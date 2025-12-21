// RiftTypes/include/RiftShared/Saves/Inventory/InventoryIds.hpp
#pragma once
#include <cstdint>
#include <cstddef>

namespace RF::Inventory
{
    // Stable content identifiers (deterministic hashes of strings, etc.)
    using ItemArchetypeID = std::uint32_t; // "STARTER_SWORD_OF_WILL"
    using PartID = std::uint32_t;  // "UC_BLADE_WILL_T0"
    using WeaponClassID = std::uint32_t;  // "BladeWeapon" / "Firearm" / "Bow"

    // Runtime/per-entity instance identity (0 = empty)
    // Keep 32-bit for Alpha; bumping to 64 later is a SAVE-EPOCH change, not a casual edit.
    using ItemInstanceID = std::uint32_t;

    inline constexpr ItemArchetypeID kInvalidArchetype{ 0u };
    inline constexpr PartID          kInvalidPart{ 0u };
    inline constexpr WeaponClassID   kInvalidWeaponClass{ 0u };
    inline constexpr ItemInstanceID  kInvalidItemInstance{ 0u };

    // Packed item flags (stable bit meanings)
    enum ItemFlags : std::uint32_t
    {
        NotTradable = (1u << 0),
        NotCraftable = (1u << 1),
        NotSalvageable = (1u << 2),

        BindCharacter = (1u << 3),
        BindAccount = (1u << 4),
    };

    // Inventory save schema epoch (NOT tuning/content epoch)
    using InventoryEpoch = std::uint32_t;
    inline constexpr InventoryEpoch kInventorySaveEpoch = 1u;

    enum class EquipSlot : std::uint8_t
    {
        MainHand = 0,
        OffHand,

        Head,
        Chest,
        Gloves,
        Legs,
        Boots,

        Ring1,
        Ring2,     // reserved
        Amulet,
        Belt,      // reserved

        Trinket,
        Relic,
        Emblem,
        Cape,

        Raid,      // special semantics (exists now, locked/hidden in Alpha)
        Count
    };

    inline constexpr std::size_t kEquipSlotCount =
        static_cast<std::size_t>(EquipSlot::Count);

    constexpr std::size_t to_index(EquipSlot s) noexcept
    {
        return static_cast<std::size_t>(s);
    }
} // namespace RF::Inventory
