// File: src/core/AbilityLoader.cpp

#include "pch.h"
#include "../../include/RiftAbilities/AbilityLoader.hpp"
#include "nlohmann/json.hpp"

#include <fstream>
#include <sstream>
#include <algorithm>

namespace RiftAbilities {

    using json = nlohmann::json;

    static bool LoadJsonFile(const std::string& path, json& out, std::string* err)
    {
        std::ifstream f(path, std::ios::binary);
        if (!f) {
            if (err) *err = "JSON open failed: " + path;
            return false;
        }

        std::stringstream ss;
        ss << f.rdbuf();

        try {
            out = json::parse(ss.str(), nullptr, true, true);
            return true;
        }
        catch (const std::exception& e) {
            if (err) *err = "JSON parse error: " + path + " : " + e.what();
            return false;
        }
    }

    static int ExtractSchemaVersion(const std::string& s)
    {
        // expects "... .vN" where N is an integer (v1, v2, etc.)
        const std::size_t pos = s.rfind(".v");
        if (pos == std::string::npos) return -1;

        int v = 0;
        try { v = std::stoi(s.substr(pos + 2)); }
        catch (...) { return -1; }
        return v;
    }

    bool LoadStatusesFile(
        const std::string& path,
        std::unordered_map<std::string, StatusID>& outNameToId,
        std::unordered_map<std::string, StatusInfo>& outDefaults,
        std::vector<std::string>* outErrors)
    {
        json j;
        std::string err;
        if (!LoadJsonFile(path, j, &err)) {
            if (outErrors) outErrors->push_back(err);
            return false;
        }

        outNameToId.clear();
        outDefaults.clear();

        if (!j.contains("statuses") || !j["statuses"].is_object()) {
            if (outErrors) outErrors->push_back("statuses missing/invalid: " + path);
            return false;
        }

        const json& S = j["statuses"];
        for (auto it = S.begin(); it != S.end(); ++it) {
            const std::string name = it.key();
            const json& obj = it.value();
            if (!obj.is_object()) continue;

            const StatusID id = obj.value("id", 0u);
            const float durS = obj.value("duration_s", 0.0f);
            if (id == 0u) continue;

            outNameToId[name] = id;
            outDefaults[name] = StatusInfo{ id, durS };
        }

        if (outNameToId.empty()) {
            if (outErrors) outErrors->push_back("no statuses loaded: " + path);
            return false;
        }

        return true;
    }

    static void AddError(std::vector<std::string>* errs, const std::string& s)
    {
        if (errs) errs->push_back(s);
    }

    static std::optional<float> TryGetNumberOpt(const json& obj, const char* key)
    {
        if (!obj.contains(key)) return std::nullopt;
        const json& v = obj[key];
        if (!v.is_number()) return std::nullopt;
        return v.get<float>();
    }

    static std::string TryGetString(const json& obj, const char* key, const std::string& fallback = {})
    {
        if (!obj.contains(key) || !obj[key].is_string()) return fallback;
        return obj[key].get<std::string>();
    }

    static void ParseAoe(const json& A, AbilityDef& a)
    {
        if (!A.contains("aoe") || !A["aoe"].is_object()) return;
        const json& O = A["aoe"];
        a.aoe.radius_m = O.value("radius_m", a.aoe.radius_m);
        a.aoe.falloff_min_pct = O.value("falloff_min_pct", a.aoe.falloff_min_pct);
    }

    static void ParseChain(const json& A, AbilityDef& a)
    {
        if (!A.contains("chain") || !A["chain"].is_object()) return;
        const json& C = A["chain"];

        a.chain.max_jumps = C.value("max_jumps", a.chain.max_jumps);
        a.chain.range_m = C.value("range_m", a.chain.range_m);

        if (C.contains("falloff") && C["falloff"].is_array()) {
            a.chain.falloff.clear();
            for (const auto& x : C["falloff"])
                if (x.is_number()) a.chain.falloff.push_back(x.get<float>());
        }
        else if (C.contains("falloff_scalars") && C["falloff_scalars"].is_array()) {
            a.chain.falloff.clear();
            for (const auto& x : C["falloff_scalars"])
                if (x.is_number()) a.chain.falloff.push_back(x.get<float>());
        }

    }

    static void ParseTags(const json& A, AbilityDef& a)
    {
        a.tag_hashes.clear();
        if (!A.contains("tags") || !A["tags"].is_array()) return;

        a.tag_hashes.reserve(A["tags"].size());
        for (const auto& t : A["tags"]) {
            if (!t.is_string()) continue;
            const std::string s = t.get<std::string>();
            a.tag_hashes.push_back(RF::Fnv1a32(s));
        }
    }

    static void ParseLocus(const json& A, AbilityDef& a)
    {
        if (!A.contains("locus") || !A["locus"].is_object()) return;
        const json& L = A["locus"];

        a.locus.radius_m = L.value("radius_m", a.locus.radius_m);
        a.locus.duration_s = L.value("duration_s", a.locus.duration_s);
        a.locus.pulse_every_s = L.value("pulse_every_s", a.locus.pulse_every_s);
        a.locus.pulse_scalar_vs_class = L.value("pulse_scalar_vs_class", a.locus.pulse_scalar_vs_class);
        a.locus.pulse_scalar_vs_class = L.value("pulse_scalar_vs_class_base", a.locus.pulse_scalar_vs_class);
    }

    static void ParseNative(const json& A, AbilityDef& a)
    {
        if (!A.contains("native") || !A["native"].is_object()) return;
        const json& N = A["native"];

        a.native.enabled = N.value("enabled", false);

        if (N.contains("handler_name") && N["handler_name"].is_string())
            a.native.handler_name = N["handler_name"].get<std::string>();
        else if (N.contains("handler") && N["handler"].is_string())
            a.native.handler_name = N["handler"].get<std::string>();

        if (!a.native.handler_name.empty())
            a.native.enabled = true;
    }
    static void ParseVariants(const json& A, AbilityDef& a) {
        if (!A.contains("variants") || !A["variants"].is_object()) {
            return; // No variants defined, logic will fall back to "Default" or empty
        }

        const json& V_Map = A["variants"];

        for (auto it = V_Map.begin(); it != V_Map.end(); ++it) {
            const std::string weaponClass = it.key(); // "Melee", "Gun", "Bow", etc.
            const json& variantData = it.value();

            VariantDef v{};

            // 1. Identify DeliveryKind by the Presence of Specific Keys
            // This is the deterministic bridge between JSON and C++ Switch-Case
            if (variantData.contains("MeleeHit")) {
                v.kind = RiftAbilities::DeliveryKind::MeleeHit;
                const json& data = variantData["MeleeHit"];
                v.range_m = data.value("range_m", 2.5f);
                v.radius_m = data.value("radius_m", 0.35f);
            }
            else if (variantData.contains("Projectile")) {
                v.kind = RiftAbilities::DeliveryKind::Projectile;
                const json& data = variantData["Projectile"];
                v.speed_ms = data.value("speed_ms", 30.0f);
                v.range_m = data.value("range_m", 30.0f);

                // Handle projectile-specific flags
                v.pierce_count = data.value("pierce_count", 0);
                v.pierce_scale = data.value("pierce_scale", 1.0f);
                v.sticky = data.value("sticky", false);
            }
            else if (variantData.contains("RayBox")) {
                v.kind = RiftAbilities::DeliveryKind::RayBox;
                const json& data = variantData["RayBox"];
                v.range_m = data.value("range_m", 3.0f);
            }

            // 2. Store in the AbilityDef map for RiftAbilitiesRuntime::PickVariant
            a.variants[weaponClass] = std::move(v);
        }
    }
    static void ParseRiftstep(const json& A, AbilityDef& a)
    {
        if (!A.contains("riftstep") || !A["riftstep"].is_object()) return;
        const json& R = A["riftstep"];

        RiftstepParams p{};
        p.max_range_m = R.value("max_range_m", p.max_range_m);
        p.radius_m = R.value("radius_m", p.radius_m);
        p.height_m = R.value("height_m", p.height_m);
        p.allowed_pen_m = R.value("allowed_pen_m", p.allowed_pen_m);

        a.riftstep = p;
    }
    static void ParseTuning(const json& A, AbilityDef& a)
    {
        if (!A.contains("tuning") || !A["tuning"].is_object()) return;
        const json& T = A["tuning"];

        a.tuning.scalar_vs_class_base = T.value("scalar_vs_class_base", a.tuning.scalar_vs_class_base);

        // Handle nested Damage Bundle
        if (T.contains("bundle") && T["bundle"].is_object()) {
            const json& B = T["bundle"];
            a.tuning.bundle.physical = B.value("physical", a.tuning.bundle.physical);
            a.tuning.bundle.radiant = B.value("radiant", a.tuning.bundle.radiant);
            a.tuning.bundle.shock = B.value("shock", a.tuning.bundle.shock);
            a.tuning.bundle.nature = B.value("nature", a.tuning.bundle.nature);
            a.tuning.bundle.frost = B.value("frost", a.tuning.bundle.frost);
        }

        // DETERMINISTIC FIX: Load the multipliers map
        if (T.contains("consume_muls") && T["consume_muls"].is_object()) {
            a.tuning.consume_muls.clear();
            const json& M = T["consume_muls"];
            for (auto it = M.begin(); it != M.end(); ++it) {
                if (it.value().is_number()) {
                    a.tuning.consume_muls[it.key()] = it.value().get<float>();
                }
            }
        }
    }
    bool AppendAbilitiesFile(
        const std::string& path,
        std::unordered_map<uint32_t, AbilityDef>& outAbilities,
        std::unordered_map<std::string, uint32_t>& outIdByPath,
        Audience forcedAudience,
        bool overwriteOnCollision,
        std::string* inOutSchema,
        std::vector<std::string>* outErrors,
        std::size_t* outAdded
    )
    {
        json j;
        std::string err;
        if (!LoadJsonFile(path, j, &err)) {
            AddError(outErrors, err);
            return false;
        }
       
        if (j.contains("schema") && j["schema"].is_string()) {
            const std::string s = j["schema"].get<std::string>();

            // Keep the first-seen schema string for reporting, but only enforce version compatibility.
            if (inOutSchema && inOutSchema->empty())
                *inOutSchema = s;

            if (inOutSchema && !inOutSchema->empty()) {
                const int v0 = ExtractSchemaVersion(*inOutSchema);
                const int v1 = ExtractSchemaVersion(s);

                // If both parse and mismatch -> hard fail (true incompatibility)
                if (v0 >= 0 && v1 >= 0 && v0 != v1) {
                    AddError(outErrors, "schema version mismatch: " + path + " (" + s + ") != (" + *inOutSchema + ")");
                    return false;
                }
            }
        }


        if (!j.contains("abilities") || !j["abilities"].is_array()) {
            AddError(outErrors, "abilities missing/invalid: " + path);
            return false;
        }

        size_t added = 0;

        for (const auto& A : j["abilities"]) {
            if (!A.is_object()) continue;

            AbilityDef a{};

            a.id_path = A.value("ability_name", "");
            if (a.id_path.empty()) continue;

            a.id_hash = A.value("id_hash", 0u);
            if (a.id_hash == 0u)
                a.id_hash = RF::Fnv1a32(a.id_path);

            a.name = A.value("name", a.id_path);

            a.className = A.value("class", A.value("class_name", ""));
            std::string kindStr = A.value("ability_kind", "Kinetic");
            if (kindStr == "Spell") a.kind = AbilityKind::Spell;
            else if (kindStr == "Hybrid") a.kind = AbilityKind::Hybrid;
            else a.kind = AbilityKind::Kinetic;
            a.level = A.value("level", 0);
            a.will_cost = A.value("will_cost", 0.0f);
            if (a.will_cost <= 0.0f && A.contains("cost") && A["cost"].is_object()) {
                a.will_cost = A["cost"].value("will", a.will_cost);
            }
            a.cooldown_s = A.value("cooldown_s", 0.0f);

            ParseTuning(A, a);
            ParseAoe(A, a);
            ParseChain(A, a);
            ParseVariants(A, a);
            ParseTags(A, a);
            ParseLocus(A, a);
            ParseNative(A, a);
            ParseRiftstep(A, a);

            // Deterministic collision rules:
            // 1) If hash exists with DIFFERENT id_path => critical (hash collision).
            // 2) If same id_path already exists => allow overwrite only if overwriteOnCollision.
            auto ex = outAbilities.find(a.id_hash);
            if (ex != outAbilities.end()) {
                if (ex->second.id_path != a.id_path) {
                    AddError(outErrors, "FATAL: id_hash collision: " + a.id_path + " collides with " + ex->second.id_path);
                    continue;
                }

                if (!overwriteOnCollision) {
                    continue;
                }
            }

            outIdByPath[a.id_path] = a.id_hash;
            outAbilities[a.id_hash] = std::move(a);
            ++added;
        }

        if (outAdded) *outAdded = added;
        return added > 0;
    }


    LoadResult LoadAllFromDirectory(
        const std::string& dir,
        Audience forcedAudience,
        bool requireStatuses,
        bool overwriteOnCollision)
    {
        LoadResult r{};
        r.ok = false;

        // Load statuses
        const std::string statuses = dir + "\\rift_statuses_v1.json";
        bool stsOK = LoadStatusesFile(statuses, r.status_name_to_id, r.status_defaults, &r.errors);
        if (requireStatuses && !stsOK) {
            return r;
        }

        bool anyAbilities = false;

        const std::vector<std::string> files = {
            dir + "\\rift_universal_abilities_v1.json",
            dir + "\\rift_player_abilities_v1.json",
            //dir + "\\rift_monster_abilities_v1.json",
            //dir + "\\rift_vaelith_abilities_v1.json"
        };

        for (const auto& file : files) {
            const bool okFile = AppendAbilitiesFile(
                file,
                r.by_id,
                r.id_by_path,
                forcedAudience,
                overwriteOnCollision,
                &r.schema,
                &r.errors);

            if (okFile) anyAbilities = true;
        }


        r.resolver = StatusResolver(
            [defs = r.status_defaults, n2id = r.status_name_to_id](const std::string& name)
            -> std::optional<StatusInfo>
            {
                auto it = defs.find(name);
                if (it != defs.end()) return it->second;

                auto jt = n2id.find(name);
                if (jt == n2id.end() || jt->second == 0u) return std::nullopt;

                return StatusInfo{ jt->second, 0.0f };
            });

        r.ok = anyAbilities && (!requireStatuses || stsOK);
        return r;
    }
 
} // namespace RiftAbilities
