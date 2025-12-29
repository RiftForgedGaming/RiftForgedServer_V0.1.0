// File: src/RiftAbilities/AbilityCatalog.cpp
#include "pch.h"
#include "include/RiftAbilities/AbilityCatalog.hpp"

#include <algorithm>

namespace RiftAbilities {

    static const std::vector<std::uint32_t>& EmptyIdList()
    {
        static const std::vector<std::uint32_t> kEmpty;
        return kEmpty;
    }

    void AbilityCatalog::clear()
    {
        ok_ = false;
        schema_.clear();
        errors_.clear();

        by_id_.clear();
        id_by_path_.clear();
        status_name_to_id_.clear();
        status_defaults_.clear();

        resolver_ = {};
        allIds_.clear();
        idsByClass_.clear();
    }

    bool AbilityCatalog::load(const AbilityCatalogConfig& cfg)
    {
        clear();

        LoadResult r = LoadAllFromDirectory(
            cfg.dir,
            cfg.forcedAudience,
            cfg.requireStatuses,
            cfg.overwriteOnCollision
        );

        errors_ = std::move(r.errors);
        ok_ = r.ok;

        if (!ok_) {
            return false;
        }

        schema_ = std::move(r.schema);
        by_id_ = std::move(r.by_id);
        id_by_path_ = std::move(r.id_by_path);
        status_name_to_id_ = std::move(r.status_name_to_id);
        status_defaults_ = std::move(r.status_defaults);

        rebuild_resolver_();
        rebuild_caches_();
        return true;
    }

    void AbilityCatalog::rebuild_resolver_()
    {
        // Resolver references the stored maps (no copies).
        // This object is intentionally non-movable/non-copyable to keep captures valid.
        const auto* defs = &status_defaults_;
        const auto* n2id = &status_name_to_id_;

        resolver_ = [defs, n2id](const std::string& name) -> std::optional<StatusInfo> {
            auto it = defs->find(name);
            if (it != defs->end()) return it->second;

            auto jt = n2id->find(name);
            if (jt == n2id->end() || jt->second == 0u) return std::nullopt;

            return StatusInfo{ jt->second, 0.0f };
            };
    }

    void AbilityCatalog::rebuild_caches_()
    {
        allIds_.clear();
        allIds_.reserve(by_id_.size());

        idsByClass_.clear();

        for (const auto& kv : by_id_) {
            const std::uint32_t id = kv.first;
            const AbilityDef& a = kv.second;

            allIds_.push_back(id);

            // You set both class_name and className in the loader; use one canonical.
            if (!a.className.empty()) {
                idsByClass_[a.className].push_back(id);
            }
        }

        std::sort(allIds_.begin(), allIds_.end());

        for (auto& ck : idsByClass_) {
            auto& v = ck.second;
            std::sort(v.begin(), v.end());
        }
    }

    const AbilityDef* AbilityCatalog::find(std::uint32_t idHash) const
    {
        auto it = by_id_.find(idHash);
        if (it == by_id_.end()) return nullptr;
        return &it->second;
    }

    std::uint32_t AbilityCatalog::id_from_path(std::string_view path) const
    {
        auto it = id_by_path_.find(std::string(path));
        if (it == id_by_path_.end()) return 0u;
        return it->second;
    }

    const std::vector<std::uint32_t>& AbilityCatalog::ids_for_class(std::string_view className) const
    {
        auto it = idsByClass_.find(std::string(className));
        if (it == idsByClass_.end()) return EmptyIdList();
        return it->second;
    }

} // namespace RiftAbilities
