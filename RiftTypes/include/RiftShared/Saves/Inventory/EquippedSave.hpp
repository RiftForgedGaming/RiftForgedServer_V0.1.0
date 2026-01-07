// RiftTypes/include/RiftShared/Saves/Inventory/EquippedSave.hpp
#pragma once
#include <array>

#include "include/RiftShared/Saves/Inventory/InventoryIds.hpp"

namespace RF::Inventory
{
    struct EquippedSave
    {
        std::array<ItemInstanceID, kEquipSlotCount> slots;

        EquippedSave() noexcept
        {
            slots.fill(kInvalidItemInstance);
        }

        void clear() noexcept
        {
            slots.fill(kInvalidItemInstance);
        }

        ItemInstanceID get(EquipSlot s) const noexcept
        {
            return slots[to_index(s)];
        }

        void set(EquipSlot s, ItemInstanceID iid) noexcept
        {
            slots[to_index(s)] = iid;
        }

        void unequip(EquipSlot s) noexcept
        {
            set(s, kInvalidItemInstance);
        }

        bool empty(EquipSlot s) const noexcept
        {
            return get(s) == kInvalidItemInstance;
        }

        // Convenience for Alpha

        ItemInstanceID main_hand() const noexcept { return get(EquipSlot::MainHand); }
        void set_main_hand(ItemInstanceID iid) noexcept { set(EquipSlot::MainHand, iid); }
        void clear_main_hand() noexcept { unequip(EquipSlot::MainHand); }
    };
} // namespace RF::Inventory
