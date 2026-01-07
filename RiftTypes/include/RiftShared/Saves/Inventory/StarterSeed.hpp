// RiftTypes/include/RiftShared/Saves/Inventory/StarterSeed.hpp
#pragma once
#include <cstdint>
#include <cstddef>
#include <span>
#include <string_view>

#include "include/RiftShared/Saves/Inventory/InventorySave.hpp" // includes InventoryIds/BagSave/EquippedSave
#include "include/RiftShared/StableId.hpp"
namespace RF::Inventory
{

    struct StarterWeaponDef
    {
        std::string_view archetype;   // e.g. "STARTER_SWORD_OF_WILL"
        std::string_view weaponClass; // e.g. "BladeWeapon"
        std::string_view part_core;   // e.g. "UC_BLADE_WILL_T0"
        std::string_view part_hand;   // e.g. "UC_GRIP_WILL_T0"
        std::string_view part_mod;    // e.g. "UC_GUARD_WILL_T0"
        std::uint32_t    flags{ 0u }; // ItemFlags bitpack (NotTradable|...|BindCharacter)
    };

    inline bool SeedStarterInventory(
        InventorySave& inv,
        std::span<const StarterWeaponDef> weapons,
        bool clearExisting = true,
        bool equipFirstMainHand = true) noexcept
    {
        if (weapons.empty())
            return false;

        if (clearExisting)
            inv.clear();

        for (const auto& w : weapons) {
            WeaponInstanceSave wi{};
            wi.iid = inv.alloc_iid();
            wi.archetype = RF::Fnv1a32(w.archetype);
            wi.weaponClass = RF::Fnv1a32(w.weaponClass);
            wi.flags = w.flags;
            wi.parts[0] = RF::Fnv1a32(w.part_core);
            wi.parts[1] = RF::Fnv1a32(w.part_hand);
            wi.parts[2] = RF::Fnv1a32(w.part_mod);

            if (!inv.bag.push_weapon(wi))
                return false;
        }

        if (equipFirstMainHand) {
            const auto& first = inv.bag.weapons[0];
            if (first.valid())
                inv.equipped.set_main_hand(first.iid);
        }

        return true;
    }

    // Alpha default: deterministic, identical for all players.
    inline bool SeedAlpha_DefaultWeapons(InventorySave& inv) noexcept
    {
        constexpr std::uint32_t kStarterFlags =
            ItemFlags::NotTradable |
            ItemFlags::NotCraftable |
            ItemFlags::NotSalvageable |
            ItemFlags::BindCharacter;

        static constexpr StarterWeaponDef kWeapons[] = {
            {
                "STARTER_SWORD_OF_WILL",
                "BladeWeapon",
                "UC_BLADE_WILL_T0",
                "UC_GRIP_WILL_T0",
                "UC_GUARD_WILL_T0",
                kStarterFlags
            },
            {
                "STARTER_RIFLE_OF_WILL",
                "Firearm",
                "UC_RECEIVER_WILL_T0",
                "UC_FIREARM_GRIP_WILL_T0",
                "UC_BARREL_WILL_T0",
                kStarterFlags
            },
            {
                "STARTER_LONGBOW_OF_WILL",
                "Bow",
                "UC_LIMB_WILL_T0",
                "UC_BOW_GRIP_WILL_T0",
                "UC_SHELF_WILL_T0",
                kStarterFlags
            }
        };

        return SeedStarterInventory(inv, std::span<const StarterWeaponDef>(kWeapons), true, true);
    }
} // namespace RF::Inventory
