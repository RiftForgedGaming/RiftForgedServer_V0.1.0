#pragma once
#include <cstdint>
#include <string>
#include <unordered_map>

namespace RiftAbilities {

    enum class StatusStacking : uint8_t { None, Refresh, Diminish };

    struct StatusDef {
        uint32_t       id = 0;
        float          duration_s = 0.f;
        StatusStacking stacking = StatusStacking::None;
        std::string    name;       // "Searing"
        // you can keep the raw data blob on the status side; abilities don't need it
    };

    struct StatusTable {
        std::unordered_map<std::string, StatusDef> by_name;
        std::unordered_map<uint32_t, std::string>  name_by_id;

        const StatusDef* get_by_name(const std::string& n) const;
        const StatusDef* get_by_id(uint32_t id) const;
    };

} // namespace RiftAbilities
