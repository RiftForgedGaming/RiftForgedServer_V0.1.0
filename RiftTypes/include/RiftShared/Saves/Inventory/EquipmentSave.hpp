// RiftTypes/include/RiftShared/Saves/Inventory/EquippedSave.hpp
#pragma once
#include <array>
#include <cstdint>

#include "include/RiftShared/Saves/Inventory/InventoryIds.hpp"

namespace RF::Inventory
{
    struct EquippedSave
    {
        std::array<ItemInstanceID, kEquipSlotCount> slots{};

        void clear() noexcept { slots = {}; }

        void set(EquipSlot s, ItemInstanceID iid) noexcept
        {
            slots[to_index(s)] = iid;
        }

        ItemInstanceID get(EquipSlot s) const noexcept
        {
            return slots[to_index(s)];
        }

        void set_main_hand(ItemInstanceID iid) noexcept { set(EquipSlot::MainHand, iid); }
        ItemInstanceID main_hand() const noexcept { return get(EquipSlot::MainHand); }
    };
} // namespace RF::Inventory
