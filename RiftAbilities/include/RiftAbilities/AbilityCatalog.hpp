// File: include/RiftAbilities/AbilityCatalog.hpp
#pragma once
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "include/RiftAbilities/AbilityLoader.hpp" // LoadResult + loader entrypoint
#include "include/RiftShared/Abilities/AbilityDef.hpp"
#include "include/RiftShared/Abilities/AbilityTypes.hpp"

namespace RiftAbilities {

    struct AbilityCatalogConfig {
        std::string dir;                 // ".\\data\\abilities"
        Audience forcedAudience{};        // keep if you intend to use it later
        bool requireStatuses{ true };
        bool overwriteOnCollision{ true };
    };

    class AbilityCatalog {
    public:
        AbilityCatalog() = default;

        AbilityCatalog(const AbilityCatalog&) = delete;
        AbilityCatalog& operator=(const AbilityCatalog&) = delete;
        AbilityCatalog(AbilityCatalog&&) = delete;
        AbilityCatalog& operator=(AbilityCatalog&&) = delete;

        bool load(const AbilityCatalogConfig& cfg);
        void clear();

        bool ok() const noexcept { return ok_; }
        std::string_view schema() const noexcept { return schema_; }

        const AbilityDef* find(std::uint32_t idHash) const;
        std::uint32_t id_from_path(std::string_view path) const;

        std::span<const std::uint32_t> all_ids_sorted() const noexcept { return allIds_; }
        const std::vector<std::uint32_t>& ids_for_class(std::string_view className) const;

        const StatusResolver& status_resolver() const noexcept { return resolver_; }
        const std::vector<std::string>& errors() const noexcept { return errors_; }

        std::size_t ability_count() const noexcept { return by_id_.size(); }

    private:
        void rebuild_resolver_();
        void rebuild_caches_();

        bool ok_{ false };
        std::string schema_;
        std::vector<std::string> errors_;

        std::unordered_map<std::uint32_t, AbilityDef> by_id_;
        std::unordered_map<std::string, std::uint32_t> id_by_path_;

        std::unordered_map<std::string, StatusID> status_name_to_id_;
        std::unordered_map<std::string, StatusInfo> status_defaults_;

        StatusResolver resolver_{};

        std::vector<std::uint32_t> allIds_;
        std::unordered_map<std::string, std::vector<std::uint32_t>> idsByClass_;
    };

} // namespace RiftAbilities
