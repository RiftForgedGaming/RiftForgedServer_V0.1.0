// ===============================================
// File: RiftAbilities/src/StatusTables.cpp
// (extends your existing file; keeps MakeStaticStatusResolver)
// ===============================================
#include "pch.h"
#include "include/RiftShared/Abilities/AbilityTypes.hpp"
#include "include/RiftShared/Abilities/StatusTables.hpp"
#include <unordered_map>

namespace RiftAbilities {

    // Already provided in your message; kept as-is.
    StatusResolver MakeStaticStatusResolver()
    {
        static const std::unordered_map<std::string, StatusInfo> kStatuses = {
            { "Searing",         StatusInfo{ 4097u, 4.0f } },
            { "Overloaded",      StatusInfo{ 4098u, 4.0f } },
            { "Seeded",          StatusInfo{ 4099u, 4.0f } },
            { "Chill",           StatusInfo{ 4100u, 2.5f } },
            { "BriefBrittle",    StatusInfo{ 4101u, 3.0f } },
            { "Frozen",          StatusInfo{ 4102u, 2.0f } },
            { "ShockVulnerable", StatusInfo{ 4103u, 4.0f } },
            { "Stunned",         StatusInfo{ 4104u, 0.95f } },
            { "Prone",           StatusInfo{ 4105u, 1.50f } },
        };

        return [](const std::string& name) -> std::optional<StatusInfo> {
            const auto it = kStatuses.find(name);
            if (it == kStatuses.end()) return std::nullopt;
            return it->second;
            };
    }

    // Implement the missing helper declared in StatusTables.hpp
    StatusLookupTable BuildDefaultStatusLookupTable()
    {
        StatusLookupTable tbl;
        tbl.byName = {
            { "Searing",         StatusInfo{ 4097u, 4.0f } },
            { "Overloaded",      StatusInfo{ 4098u, 4.0f } },
            { "Seeded",          StatusInfo{ 4099u, 4.0f } },
            { "Chill",           StatusInfo{ 4100u, 2.5f } },
            { "BriefBrittle",    StatusInfo{ 4101u, 3.0f } },
            { "Frozen",          StatusInfo{ 4102u, 2.0f } },
            { "ShockVulnerable", StatusInfo{ 4103u, 4.0f } },
            { "Stunned",         StatusInfo{ 4104u, 0.95f } },
            { "Prone",           StatusInfo{ 4105u, 1.50f } },
        };
        return tbl;
    }

} // namespace RiftAbilities
