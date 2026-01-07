// RiftTypes/include/RiftShared/Saves/Inventory/BagSave.hpp

#pragma once
#include <array>
#include <cstdint>
#include <cstddef>

#include "include/RiftShared/Saves/Inventory/InventoryIds.hpp"

namespace RF::Inventory
{
    // Alpha bag is weapons-only. Keep it simple and deterministic.
    // Stable-slot semantics: slots do NOT shift when you remove an item.

    struct WeaponInstanceSave
    {
        ItemInstanceID  iid{ kInvalidItemInstance };
        ItemArchetypeID archetype{ kInvalidArchetype };
        WeaponClassID   weaponClass{ kInvalidWeaponClass };
        std::uint32_t   flags{ 0u };

        // Convention for alpha:
        // [0]=CORE, [1]=HANDLING, [2]=MODIFIER
        std::array<PartID, 3> parts{ { kInvalidPart, kInvalidPart, kInvalidPart } };

        constexpr bool valid() const noexcept
        {
            return iid != kInvalidItemInstance && archetype != kInvalidArchetype;
        }
    };

    struct BagSave
    {
        // Alpha scope: three starter weapons + headroom for debug/admin grants.
        static constexpr std::size_t kMaxWeapons = 16;

        std::array<WeaponInstanceSave, kMaxWeapons> weapons{};
        std::uint8_t weaponCount{ 0 };

        // Optional: UI selection (slot index). Independent of equipped.
        std::uint8_t selectedIndex{ 0 };

        void clear() noexcept
        {
            weapons = {};
            weaponCount = 0;
            selectedIndex = 0;
        }

        constexpr bool empty() const noexcept { return weaponCount == 0; }

        // Finds the first occupied slot index; returns 0 if none.
        std::uint8_t first_occupied_or_zero() const noexcept
        {
            for (std::uint8_t i = 0; i < static_cast<std::uint8_t>(kMaxWeapons); ++i)
                if (weapons[i].valid()) return i;
            return 0;
        }

        // Stable-slot insert: first empty slot.
        // Returns false if full.
        bool push_weapon(const WeaponInstanceSave& w) noexcept
        {
            if (!w.valid()) return false;
            if (weaponCount >= static_cast<std::uint8_t>(kMaxWeapons)) return false;

            for (std::uint8_t i = 0; i < static_cast<std::uint8_t>(kMaxWeapons); ++i) {
                if (!weapons[i].valid()) {
                    weapons[i] = w;
                    ++weaponCount;

                    // If bag was empty, keep selection valid.
                    if (weaponCount == 1) selectedIndex = i;
                    return true;
                }
            }
            return false;
        }

        // Stable-slot remove: clears the slot and does NOT shift others.
        bool remove_weapon_by_iid(ItemInstanceID iid) noexcept
        {
            if (iid == kInvalidItemInstance) return false;

            for (std::uint8_t i = 0; i < static_cast<std::uint8_t>(kMaxWeapons); ++i) {
                if (weapons[i].iid == iid) {
                    weapons[i] = {};
                    if (weaponCount > 0) --weaponCount;

                    if (selectedIndex == i)
                        selectedIndex = first_occupied_or_zero();

                    return true;
                }
            }
            return false;
        }

        const WeaponInstanceSave* find_weapon(ItemInstanceID iid) const noexcept
        {
            if (iid == kInvalidItemInstance) return nullptr;

            for (std::uint8_t i = 0; i < static_cast<std::uint8_t>(kMaxWeapons); ++i)
                if (weapons[i].iid == iid) return &weapons[i];

            return nullptr;
        }
        // Add this helper inside BagSave struct
        const WeaponInstanceSave* find_weapon_by_archetype(ItemArchetypeID arch) const noexcept
        {
            if (arch == kInvalidArchetype) return nullptr;

            for (std::uint8_t i = 0; i < static_cast<std::uint8_t>(kMaxWeapons); ++i) {
                if (weapons[i].valid() && weapons[i].archetype == arch) {
                    return &weapons[i];
                }
            }
            return nullptr;
        }
    };

} // namespace RF::Inventory
