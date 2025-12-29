// File: include/RiftAbilities/AbilityLoader.hpp

#pragma once
#include "include/RiftShared/Abilities/AbilityDef.hpp"
#include "include/RiftShared/Abilities/AbilityTypes.hpp"
#include "include/RiftShared/StableId.hpp"

#include <string>
#include <string_view>
#include <vector>
#include <unordered_map>
#include <optional>

namespace RiftAbilities {

    struct LoadResult {
        std::string schema;
        std::unordered_map<uint32_t, AbilityDef> by_id;
        std::unordered_map<std::string, uint32_t> id_by_path;
        std::unordered_map<std::string, StatusID>  status_name_to_id;
        std::unordered_map<std::string, StatusInfo> status_defaults;
        StatusResolver resolver{};
        bool ok{ false };
        std::vector<std::string> errors;
    };

    // REMOVE THIS (it should come from RF::StableId.hpp)
    // uint32_t fnv1a32(std::string_view s);

    bool LoadStatusesFile(
        const std::string& path,
        std::unordered_map<std::string, StatusID>& outNameToId,
        std::unordered_map<std::string, StatusInfo>& outDefaults,
        std::vector<std::string>* outErrors = nullptr
    );

    bool AppendAbilitiesFile(
        const std::string& path,
        std::unordered_map<uint32_t, AbilityDef>& outAbilities,
        std::unordered_map<std::string, uint32_t>& outIdByPath,
        Audience forcedAudience,
        bool overwriteOnCollision,
        std::string* inOutSchema,
        std::vector<std::string>* outErrors = nullptr,
        std::size_t* outAdded = nullptr
    );

    LoadResult LoadAllFromDirectory(
        const std::string& dir,
        Audience forcedAudience,
        bool requireStatuses = true,
        bool overwriteOnCollision = true
    );

} // namespace RiftAbilities
