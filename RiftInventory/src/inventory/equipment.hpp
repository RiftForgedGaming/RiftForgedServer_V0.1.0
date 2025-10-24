// equipment.hpp
#pragma once
#include <array>
#include <optional>
#include "item_types.hpp"
#include "item_instance.hpp"

namespace RF::Inv {

    // Functional armor & accessories (not weapons)
    struct EquipmentSet {
        std::array<std::optional<ItemInstance>, static_cast<size_t>(Slot::COUNT)> slots;

        const ItemInstance* get(Slot s) const {
            return slots[static_cast<size_t>(s)].has_value() ? &*slots[static_cast<size_t>(s)] : nullptr;
        }
        ItemInstance* get(Slot s) {
            return slots[static_cast<size_t>(s)].has_value() ? &*slots[static_cast<size_t>(s)] : nullptr;
        }
    };

    // Cosmetic equipment (visual-only)
    struct CosmeticSet {
        std::array<std::optional<ItemInstance>, static_cast<size_t>(CosmeticSlot::COUNT)> slots;
    };

    struct WeaponSet {
        // Each set can hold main/off; off may be empty if two-handed weapon occupies main.
        std::optional<ItemInstance> mainHand;
        std::optional<ItemInstance> offHand;
        // Helper: consider this set "fixed" if required positions are filled.
        bool isFixed() const {
            // If main is 2H, off is not required
            if (mainHand && offHand) return true;
            if (mainHand && !offHand) return true; // accept 2H or single-weapon set
            return false;
        }
    };

    struct Loadout {
        // Two weapon sets per loadout: A and B (quick-swap)
        WeaponSet setA;
        WeaponSet setB;
    };

} // namespace RF::Inv
