// ===============================================
// File: RiftAbilities/src/StatusData.cpp
// ===============================================
#include "include/RiftShared/Abilities/StatusData.hpp"

namespace RiftAbilities {

    const StatusDef* StatusTable::get_by_name(const std::string& n) const
    {
        auto it = by_name.find(n);
        if (it == by_name.end()) return nullptr;
        return &it->second;
    }

    const StatusDef* StatusTable::get_by_id(uint32_t id) const
    {
        auto it = name_by_id.find(id);
        if (it == name_by_id.end()) return nullptr;
        return get_by_name(it->second);
    }

} // namespace RiftAbilities
