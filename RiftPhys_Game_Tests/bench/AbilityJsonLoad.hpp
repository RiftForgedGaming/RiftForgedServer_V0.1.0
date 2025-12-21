#pragma once

#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <fstream>
#include <iostream>
#include <optional>
#include <cstdint>
#include <type_traits>
#include <utility>

#include "nlohmann/json.hpp"
#include "include/RiftAbilities/AbilityData.hpp"

namespace RD = RiftAbilities;
using json = nlohmann::json;

namespace rf_ability_json_detail
{
    // Deterministic hash (do NOT use std::hash for ids you want stable across machines/builds)
    inline uint32_t fnv1a_32(std::string_view s)
    {
        uint32_t h = 2166136261u;
        for (unsigned char c : s) {
            h ^= uint32_t(c);
            h *= 16777619u;
        }
        return h;
    }

    inline bool LoadJsonFile(const std::string& path, json& j)
    {
        std::ifstream f(path, std::ios::binary);
        if (!f) {
            std::cout << "[E] JSON open failed: " << path << "\n";
            return false;
        }

        std::string s((std::istreambuf_iterator<char>(f)), {});
        try {
            j = json::parse(
                s,
                /*cb*/nullptr,
                /*allow_exceptions=*/true,
                /*ignore_comments=*/true);
            return true;
        }
        catch (const std::exception& e) {
            std::cout << "[E] JSON parse error at " << path << ": " << e.what() << "\n";
            return false;
        }
    }

    // --- StatusInfo member detection (keeps this header resilient if you tweak StatusInfo later) ---
    template<class T, class = void> struct has_id : std::false_type {};
    template<class T> struct has_id<T, std::void_t<decltype(std::declval<T&>().id)>> : std::true_type {};

    template<class T, class = void> struct has_duration_s : std::false_type {};
    template<class T> struct has_duration_s<T, std::void_t<decltype(std::declval<T&>().duration_s)>> : std::true_type {};

    template<class T, class = void> struct has_durationS : std::false_type {};
    template<class T> struct has_durationS<T, std::void_t<decltype(std::declval<T&>().durationS)>> : std::true_type {};

    template<class T, class = void> struct has_data : std::false_type {};
    template<class T> struct has_data<T, std::void_t<decltype(std::declval<T&>().data)>> : std::true_type {};

    inline RD::StatusInfo MakeStatusInfo(uint32_t id, float baseDurS)
    {
        RD::StatusInfo si{};
        si.id = id;
        si.base_duration_s = baseDurS;
        return si;
    }


    // --- VariantDef member detection (same resiliency trick) ---
    template<class T, class = void> struct has_kind : std::false_type {};
    template<class T> struct has_kind<T, std::void_t<decltype(std::declval<T&>().kind)>> : std::true_type {};

    template<class T, class = void> struct has_radius_m : std::false_type {};
    template<class T> struct has_radius_m<T, std::void_t<decltype(std::declval<T&>().radius_m)>> : std::true_type {};

    template<class T, class = void> struct has_range_m : std::false_type {};
    template<class T> struct has_range_m<T, std::void_t<decltype(std::declval<T&>().range_m)>> : std::true_type {};

    template<class T, class = void> struct has_arc_deg : std::false_type {};
    template<class T> struct has_arc_deg<T, std::void_t<decltype(std::declval<T&>().arc_deg)>> : std::true_type {};

    template<class T, class = void> struct has_min_pct : std::false_type {};
    template<class T> struct has_min_pct<T, std::void_t<decltype(std::declval<T&>().min_pct)>> : std::true_type {};

    // If your VariantDef uses different member names (radiusM, arcDeg, etc), add more traits here.
}

// --------------------------------------------------------
// Statuses: name -> id + default StatusInfo
// (matches rift_statuses_v1.json)
// --------------------------------------------------------
inline bool LoadStatuses(
    const std::string& path,
    std::unordered_map<std::string, uint32_t>& name2id,
    std::unordered_map<std::string, RD::StatusInfo>& defaults)
{
    json j;
    if (!rf_ability_json_detail::LoadJsonFile(path, j)) return false;

    name2id.clear();
    defaults.clear();

    const json S = (j.contains("statuses") && j["statuses"].is_object())
        ? j["statuses"]
        : json::object();

    for (auto it = S.begin(); it != S.end(); ++it) {
        const std::string name = it.key();
        const json& obj = it.value();

        uint32_t id = obj.value("id", 0u);
        float durS = obj.value("duration_s", 0.0f);
        float data = 0.0f;

        if (obj.contains("data") && obj["data"].is_object()) {
            for (auto jt = obj["data"].begin(); jt != obj["data"].end(); ++jt) {
                if (jt.value().is_number()) { data = jt.value().get<float>(); break; }
            }
        }
        float durS = obj.value("duration_s", 0.0f);

        if (id != 0u) {
            name2id[name] = id;
            defaults[name] = rf_ability_json_detail::MakeStatusInfo(id, durS);
        }

    }

    std::cout << "[I] LoadStatuses: loaded " << name2id.size()
        << " statuses from " << path << "\n";
    return !name2id.empty();
}

// --------------------------------------------------------
// Abilities: load JSON into RD::AbilityPack (RD::AbilityDef)
// --------------------------------------------------------
inline bool LoadAbilitiesPackFromFile(const std::string& path, RD::AbilityPack& out)
{
    json j;
    if (!rf_ability_json_detail::LoadJsonFile(path, j)) return false;

    if (!j.contains("abilities") || !j["abilities"].is_array()) {
        std::cout << "[E] LoadAbilitiesPackFromFile: 'abilities' missing in " << path << "\n";
        return false;
    }

    out.schema = j.value("schema", out.schema);
    out.by_id.clear();
    out.id_by_path.clear();

    size_t added = 0;

    for (const auto& A : j["abilities"]) {
        RD::AbilityDef a{};

        a.id_path = A.value("id_path", "");
        if (a.id_path.empty()) continue;

        // Prefer explicit id_hash from file if present; else compute stable hash
        a.id_hash = A.value("id_hash", 0u);
        if (a.id_hash == 0u)
            a.id_hash = rf_ability_json_detail::fnv1a_32(a.id_path);

        a.name = A.value("name", a.id_path);

        // accept both "class" and "class_name"
        a.class_name = A.value("class", A.value("class_name", ""));
        a.className = a.class_name;

        a.level = A.value("level", 0);

        // Avoid json.value(..., json::object()) overload weirdness: use contains + []
        const json COST = (A.contains("cost") && A["cost"].is_object()) ? A["cost"] : json::object();
        const json FLAGS = (A.contains("flags") && A["flags"].is_object()) ? A["flags"] : json::object();
        const json TUNING = (A.contains("tuning") && A["tuning"].is_object()) ? A["tuning"] : json::object();

        a.will_cost = COST.value("will", 0.0f);
        a.cooldown_s = A.value("cooldown_s", 0.0f);
        a.crit_bonus = FLAGS.value("crit_bonus", 0.0f);

        // tuning scalar
        const float scalar =
            TUNING.value("scalar_vs_class_base", TUNING.value("scalar_vs_sb", 1.0f));
        a.tuning.scalar_vs_class_base = scalar;
        a.tuning.scalarVsBase = scalar;

        // tuning bundle
        const json B = (TUNING.contains("bundle") && TUNING["bundle"].is_object())
            ? TUNING["bundle"]
            : json::object();

        a.tuning.bundle.physical = B.value("physical", 0.0f);
        a.tuning.bundle.radiant = B.value("radiant", 0.0f);
        a.tuning.bundle.shock = B.value("shock", 0.0f);
        a.tuning.bundle.nature = B.value("nature", 0.0f);
        a.tuning.bundle.frost = B.value("frost", 0.0f);
        a.tuning.bundle.voidd = B.value("void", 0.0f);

        // tuning.consume_muls
        if (TUNING.contains("consume_muls") && TUNING["consume_muls"].is_object()) {
            for (auto& kv : TUNING["consume_muls"].items())
                a.tuning.consume_muls[kv.key()] = kv.value().get<float>();
        }

        // statuses: merge flags.applies + root applies + per-status overrides
        std::unordered_map<std::string, std::optional<float>> applyMap;

        auto addApply = [&](const std::string& n, std::optional<float> durOverride) {
            if (n.empty()) return;
            auto& slot = applyMap[n];
            if (durOverride.has_value()) slot = durOverride;
            };

        if (FLAGS.contains("applies") && FLAGS["applies"].is_array()) {
            for (const auto& s : FLAGS["applies"])
                if (s.is_string()) addApply(s.get<std::string>(), std::nullopt);
        }
        if (A.contains("applies") && A["applies"].is_array()) {
            for (const auto& s : A["applies"])
                if (s.is_string()) addApply(s.get<std::string>(), std::nullopt);
        }

        if (A.contains("statuses") && A["statuses"].is_object()) {
            for (auto it = A["statuses"].begin(); it != A["statuses"].end(); ++it) {
                const std::string sname = it.key();
                const json& sobj = it.value();
                if (sobj.is_object() && sobj.contains("duration_s") && sobj["duration_s"].is_number()) {
                    addApply(sname, sobj["duration_s"].get<float>());
                }
                else {
                    addApply(sname, std::nullopt);
                }
            }
        }

        a.applies.clear();
        a.applies.reserve(applyMap.size());
        for (auto& kv : applyMap) {
            RD::StatusApplyDef sd{};
            sd.name = kv.first;
            sd.duration_override_s = kv.second;
            a.applies.push_back(std::move(sd));
        }

        // variants (safe default "All"; map ground-target-ish variants to Radial)
        RD::VariantDef v{};
        bool set = false;

        if (A.contains("variants") && A["variants"].is_object()) {
            const json& V = A["variants"];

            auto pick = [&](const json& obj) {
                using rf_ability_json_detail::has_kind;
                using rf_ability_json_detail::has_radius_m;
                using rf_ability_json_detail::has_min_pct;
                using rf_ability_json_detail::has_range_m;
                using rf_ability_json_detail::has_arc_deg;

                if (obj.contains("Radial")) {
                    const json R = obj["Radial"];
                    if constexpr (has_kind<RD::VariantDef>::value) v.kind = RD::DeliveryKind::Radial;
                    if constexpr (has_radius_m<RD::VariantDef>::value) v.radius_m = R.value("radius_m", 0.0f);
                    if constexpr (has_min_pct<RD::VariantDef>::value)  v.min_pct = R.value("min_pct", 1.0f);
                }
                else if (obj.contains("RayBox")) {
                    const json R = obj["RayBox"];
                    if constexpr (has_kind<RD::VariantDef>::value) v.kind = RD::DeliveryKind::RayBox;
                    if constexpr (has_range_m<RD::VariantDef>::value) v.range_m = R.value("range_m", 2.5f);
                    if constexpr (has_arc_deg<RD::VariantDef>::value) v.arc_deg = R.value("arc_deg", 20.f);
                }
                else if (obj.contains("Projectile")) {
                    const json R = obj["Projectile"];
                    if constexpr (has_kind<RD::VariantDef>::value) v.kind = RD::DeliveryKind::Projectile;
                    if constexpr (has_range_m<RD::VariantDef>::value) v.range_m = R.value("range_m", 25.0f);
                }
                else if (obj.contains("Cone")) {
                    const json R = obj["Cone"];
                    if constexpr (has_kind<RD::VariantDef>::value) v.kind = RD::DeliveryKind::Cone;
                    if constexpr (has_range_m<RD::VariantDef>::value) v.range_m = R.value("range_m", 4.0f);
                    if constexpr (has_arc_deg<RD::VariantDef>::value) v.arc_deg = R.value("arc_deg", 120.f);
                }
                else if (obj.contains("PBAoE") || obj.contains("SelfPBAoE")) {
                    if constexpr (has_kind<RD::VariantDef>::value) v.kind = RD::DeliveryKind::SelfPBAoE;
                }
                else if (obj.contains("GroundTarget") ||
                    obj.contains("RadialOrGround") ||
                    obj.contains("ProjectileGround") ||
                    obj.contains("ProjectileBeacon"))
                {
                    // Your enum doesn't have GroundTarget; treat it as Radial.
                    if constexpr (has_kind<RD::VariantDef>::value) v.kind = RD::DeliveryKind::Radial;
                }
                else {
                    if constexpr (has_kind<RD::VariantDef>::value) v.kind = RD::DeliveryKind::SelfCast;
                }

                set = true;
                };

            if (V.contains("All") && V["All"].is_object()) pick(V["All"]);
            else {
                for (auto it = V.begin(); it != V.end() && !set; ++it)
                    if (it.value().is_object()) pick(it.value());
            }
        }

        if (!set) {
            if constexpr (rf_ability_json_detail::has_kind<RD::VariantDef>::value)
                v.kind = RD::DeliveryKind::SelfCast;
        }

        a.variants.clear();
        a.variants["All"] = v;

        const uint32_t id = a.id_hash;
        out.id_by_path[a.id_path] = id;
        out.by_id.emplace(id, std::move(a));
        ++added;
    }

    std::cout << "[I] LoadAbilitiesPackFromFile: " << added
        << " abilities from " << path << "\n";
    return added > 0;
}

// --------------------------------------------------------
// StatusResolver builder (your StatusResolver is a std::function<optional<StatusInfo>(name)>)
// --------------------------------------------------------
inline RD::StatusResolver MakeResolverFrom(
    const std::unordered_map<std::string, uint32_t>& n2id,
    const std::unordered_map<std::string, RD::StatusInfo>& defs)
{
    return RD::StatusResolver(
        [n2id, defs](const std::string& name) -> std::optional<RD::StatusInfo>
        {
            auto it = defs.find(name);
            if (it != defs.end()) return it->second;

            auto jt = n2id.find(name);
            if (jt == n2id.end() || jt->second == 0u) return std::nullopt;

            // fallback: id-only StatusInfo
            return rf_ability_json_detail::MakeStatusInfo(jt->second, 0.0f);
        });
}
