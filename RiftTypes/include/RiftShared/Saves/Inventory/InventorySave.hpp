// RiftTypes/include/RiftShared/Saves/Inventory/InventorySave.hpp
#pragma once

#include "include/RiftShared/Saves/Inventory/InventoryIds.hpp"
#include "include/RiftShared/Saves/Inventory/BagSave.hpp"
#include "include/RiftShared/Saves/Inventory/EquippedSave.hpp"

namespace RF::Inventory
{
    struct InventorySave
    {
        InventoryEpoch epoch{ kInventorySaveEpoch };

        // Per-entity iid allocator. Deterministic, not tied to tuning.
        ItemInstanceID nextIid{ 1u };

        EquippedSave equipped{};
        BagSave      bag{};

        void clear() noexcept { *this = {}; }

        ItemInstanceID alloc_iid() noexcept
        {
            if (nextIid == 0u) nextIid = 1u; // never hand out 0
            return nextIid++;
        }
    };
} // namespace RF::Inventory
