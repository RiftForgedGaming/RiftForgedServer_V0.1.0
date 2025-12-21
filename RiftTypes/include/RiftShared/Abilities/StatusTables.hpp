// File: RiftAbilities/include/RiftAbilities/StatusTables.hpp
#pragma once
#include <unordered_map>
#include <string>
#include <optional>

#include "include/RiftShared/Abilities/AbilityDef.hpp" // StatusInfo, StatusResolver

namespace RiftAbilities {

    // Renamed to avoid collision with StatusData.hpp::StatusTable
    struct StatusLookupTable {
        std::unordered_map<std::string, StatusInfo> byName;

        std::optional<StatusInfo> Resolve(const std::string& name) const {
            auto it = byName.find(name);
            if (it == byName.end()) return std::nullopt;
            return it->second;
        }

        StatusResolver MakeResolver() const {
            return [this](const std::string& name) -> std::optional<StatusInfo> {
                auto it = byName.find(name);
                if (it == byName.end()) return std::nullopt;
                return it->second;
                };
        }
    };

    // Optional helper if you want a table form (not required for your loader path)
    StatusLookupTable BuildDefaultStatusLookupTable();

} // namespace RiftAbilities
