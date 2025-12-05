// AbilityLoader.hpp (API; implement with nlohmann::json)
#pragma once
#include "AbilityData.hpp"
#include <string>
#include <vector>
#include <memory>
#include <unordered_map>

namespace RiftAbilities {

    // Forward declaration – defined in AbilityData.hpp (or later)
    struct Pack;

    // Load & validate one pack (status name→id validation can be a callback)
    std::shared_ptr<Pack> LoadAbilityPackFromFile(
        const std::string& path,
        Audience forcedAudience,
        const std::unordered_map<std::string, int>& statusNameToId
    );

    // Merge convenience (later files replace same idPath)
    std::shared_ptr<Pack> MergePacks(
        const std::vector<std::shared_ptr<Pack>>& packs
    );

    // Simple FNV-1a32 helper
    uint32_t fnv1a32(const std::string& s);

} // namespace RiftAbilities
