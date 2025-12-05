#pragma once

#include <string>
#include <unordered_map>
#include <fstream>
#include <iostream>

#include "nlohmann/json.hpp"
#include "include/RiftAbilities/AbilityData.hpp"

namespace RD = RiftAbilitiesData;
using json = nlohmann::json;

// --------------------------------------------------------
// Small helper: robust JSON loader with comments allowed
// --------------------------------------------------------
inline bool load_json_file(const std::string& path, json& j) {
    std::ifstream f(path, std::ios::binary);
    if (!f) {
        std::cout << "[E] JSON open failed: " << path << "\n";
        return false;
    }
    std::string s((std::istreambuf_iterator<char>(f)), {});
    try {
        j = json::parse(s, /*cb*/nullptr,
            /*allow_exceptions=*/true,
            /*ignore_comments=*/true);
        return true;
    }
    catch (const std::exception& e) {
        std::cout << "[E] JSON parse error at " << path << ": "
            << e.what() << "\n";
        return false;
    }
}

// --------------------------------------------------------
// Statuses: name -> id + default StatusApplyData
// (matches rift_statuses_v1.json + your RD::StatusApplyData)
// --------------------------------------------------------
inline bool LoadStatuses(
    const std::string& path,
    std::unordered_map<std::string, uint32_t>& name2id,
    std::unordered_map<std::string, RD::StatusApplyData>& defaults)
{
    json j;
    if (!load_json_file(path, j)) return false;

    name2id.clear();
    defaults.clear();

    const auto& S =
        j.contains("statuses") && j["statuses"].is_object()
        ? j["statuses"]
        : json::object();

    for (auto it = S.begin(); it != S.end(); ++it) {
        const std::string name = it.key();
        const auto& obj = it.value();

        uint32_t id = obj.value("id", 0u);
        float    dur = obj.value("duration_s", 0.0f);
        float    data = 0.0f;

        if (obj.contains("data") && obj["data"].is_object()) {
            for (auto jt = obj["data"].begin(); jt != obj["data"].end(); ++jt) {
                if (jt.value().is_number()) {
                    data = jt.value().get<float>();
                    break;
                }
            }
        }

        if (id) {
            name2id[name] = id;
            defaults[name] = RD::StatusApplyData{ dur, data };
        }
    }

    std::cout << "[I] LoadStatuses: loaded " << name2id.size()
        << " statuses from " << path << "\n";
    return !name2id.empty();
}

// --------------------------------------------------------
// Abilities: load JSON packs into RD::Pack (RD::Ability)
// (this is basically what you had in RiftInventory_Bench)
// --------------------------------------------------------
inline bool LoadAbilitiesPackFromFile(const std::string& path,
    RD::Pack& out)
{
    json j;
    if (!load_json_file(path, j)) return false;
    if (!j.contains("abilities") || !j["abilities"].is_array()) {
        std::cout << "[E] LoadAbilitiesPackFromFile: 'abilities' missing in "
            << path << "\n";
        return false;
    }

    size_t added = 0;
    for (const auto& A : j["abilities"]) {
        RD::Ability a{};

        a.idPath = A.value("id_path", "");
        if (a.idPath.empty()) continue;

        a.idHash = (uint32_t)std::hash<std::string>{}(a.idPath);
        a.name = A.value("name", a.idPath);
        a.className = A.value("class", "");
        a.level = A.value("level", 0);

        const auto COST = A.value("cost", json::object());
        const auto FLAGS = A.value("flags", json::object());
        const auto TUNING = A.value("tuning", json::object());

        a.willCost = COST.value("will", 0.0f);
        a.cooldownS = A.value("cooldown_s", 0.0f);
        a.critBonus = FLAGS.value("crit_bonus", 0.0f);

        a.tuning.scalarVsBase =
            TUNING.value("scalar_vs_class_base",
                TUNING.value("scalar_vs_sb", 1.0f));

        const auto B = TUNING.value("bundle", json::object());
        a.tuning.bundle.physical = B.value("physical", 0.0f);
        a.tuning.bundle.radiant = B.value("radiant", 0.0f);
        a.tuning.bundle.shock = B.value("shock", 0.0f);
        a.tuning.bundle.nature = B.value("nature", 0.0f);
        a.tuning.bundle.frost = B.value("frost", 0.0f);
        a.tuning.bundle.voidd = B.value("void", 0.0f);

        // flags.applies / flags.consumes
        if (FLAGS.contains("applies"))
            for (auto& s : FLAGS["applies"])
                a.applies.push_back(s.get<std::string>());
        if (FLAGS.contains("consumes"))
            for (auto& s : FLAGS["consumes"])
                a.consumes.push_back(s.get<std::string>());

        // root-level applies / consumes (older shape)
        if (A.contains("applies"))
            for (auto& s : A["applies"])
                a.applies.push_back(s.get<std::string>());
        if (A.contains("consumes"))
            for (auto& s : A["consumes"])
                a.consumes.push_back(s.get<std::string>());

        // tuning.consume_muls
        if (TUNING.contains("consume_muls") &&
            TUNING["consume_muls"].is_object())
        {
            for (auto& kv : TUNING["consume_muls"].items())
                a.tuning.consumeMuls[kv.key()] = kv.value().get<float>();
        }

        // per-status overrides
        if (A.contains("statuses") && A["statuses"].is_object()) {
            for (auto it = A["statuses"].begin(); it != A["statuses"].end(); ++it) {
                RD::StatusApplyData sd{};
                sd.durationS = it.value().value("duration_s", 0.0f);
                if (it.value().contains("data") && it.value()["data"].is_object()) {
                    for (auto jt = it.value()["data"].begin();
                        jt != it.value()["data"].end(); ++jt) {
                        if (jt.value().is_number()) {
                            sd.data = jt.value().get<float>();
                            break;
                        }
                    }
                }
                a.applyExtra[it.key()] = sd;
            }
        }

        // variants -> pick All, else first family
        RD::Variant v{};
        bool set = false;
        if (A.contains("variants") && A["variants"].is_object()) {
            const auto& V = A["variants"];
            auto pick = [&](const json& obj) {
                if (obj.contains("Radial")) {
                    v.kind = RD::DeliveryKind::Radial;
                    auto R = obj["Radial"];
                    v.radiusM = R.value("radius_m", 0.0f);
                    v.minPct = R.value("min_pct", 1.0f);
                }
                else if (obj.contains("RayBox")) {
                    v.kind = RD::DeliveryKind::RayBox;
                    auto R = obj["RayBox"];
                    v.rangeM = R.value("range_m", 2.5f);
                    v.arcDeg = R.value("arc_deg", 20.f);
                }
                else if (obj.contains("Projectile")) {
                    v.kind = RD::DeliveryKind::Projectile;
                    auto R = obj["Projectile"];
                    v.rangeM = R.value("range_m", 25.0f);
                }
                else if (obj.contains("Cone")) {
                    v.kind = RD::DeliveryKind::Cone;
                    auto R = obj["Cone"];
                    v.rangeM = R.value("range_m", 4.0f);
                    v.arcDeg = R.value("arc_deg", 120.f);
                }
                else if (obj.contains("SelfCast")) {
                    v.kind = RD::DeliveryKind::SelfCast;
                }
                else if (obj.contains("PBAoE") || obj.contains("SelfPBAoE")) {
                    v.kind = RD::DeliveryKind::SelfPBAoE;
                }
                else if (obj.contains("GroundTarget") ||
                    obj.contains("RadialOrGround") ||
                    obj.contains("ProjectileGround") ||
                    obj.contains("ProjectileBeacon")) {
                    v.kind = RD::DeliveryKind::GroundTarget;
                }
                else {
                    v.kind = RD::DeliveryKind::SelfCast;
                }
                set = true;
                };

            if (V.contains("All")) pick(V["All"]);
            else {
                for (auto it = V.begin(); it != V.end() && !set; ++it)
                    if (it.value().is_object()) pick(it.value());
            }
        }
        if (!set) v.kind = RD::DeliveryKind::SelfCast;

        a.variants["All"] = v;

        out.byId[a.idHash] = std::move(a);
        ++added;
    }

    std::cout << "[I] LoadAbilitiesPackFromFile: " << added
        << " abilities from " << path << "\n";
    return added > 0;
}

// --------------------------------------------------------
// Build StatusResolver from maps
// (matches your existing RD::StatusResolver shape)
// --------------------------------------------------------
inline RD::StatusResolver MakeResolverFrom(
    const std::unordered_map<std::string, uint32_t>& n2id,
    const std::unordered_map<std::string, RD::StatusApplyData>& defs)
{
    RD::StatusResolver SR;
    SR.toId = [n2id](const std::string& n) -> uint32_t {
        auto it = n2id.find(n);
        return (it == n2id.end()) ? 0u : it->second;
        };
    SR.defaults = [defs](const std::string& n)
        -> std::optional<RD::StatusApplyData>
        {
            auto it = defs.find(n);
            if (it == defs.end()) return std::nullopt;
            return it->second;
        };
    return SR;
}
