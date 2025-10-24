// item_instance.hpp
#pragma once
#include <cstdint>
#include <vector>
#include "item_types.hpp"
#include "item_defs.hpp"

namespace RF::Inv {

    struct ItemInstance {
        ItemId      iid{};       // unique per instance
        ItemDefId   def{};       // links to ItemDef
        uint32_t    quantity{ 1 }; // >1 for stackables (consumables, mats)
        float       durability{ 1.f }; // 0..1 (weapons/armor)
        std::vector<Roll> rolls; // random affixes (alpha: empty)

        bool stackable() const { return quantity > 1; }
    };

} // namespace RF::Inv
