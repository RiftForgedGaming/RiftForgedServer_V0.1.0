// File: AscensionTrees.cpp

#include "pch.h"
#include "../include/RiftAscension/AscensionTypes.hpp"
#include "../include/RiftAscension/IDataSource.hpp"
#include "include/RiftShared/Entity.hpp"           // for AscensionComponent::kNodeCount
#include <nlohmann/json.hpp>
#include <fstream>
#include <stdexcept>

namespace RF::Ascension {

    static NodeKind ParseNodeKind(const std::string& s);
    static ClassId  ParseClass(const std::string& s);

    struct JsonDataSource : IDataSource
    {
        AscensionTreeDef solar{};
        AscensionTreeDef rift{};
        static NodeKind ParseNodeKind(const std::string& s)
        {
            if (s == "start")        return NodeKind::Start;
            if (s == "minor")        return NodeKind::Minor;
            if (s == "major")        return NodeKind::Major;
            if (s == "mastery")      return NodeKind::Mastery;
            if (s == "surge_mastery")return NodeKind::SurgeMastery;
            if (s == "capstone")     return NodeKind::Capstone;
            if (s == "utility")      return NodeKind::Utility;
            if (s == "sink")         return NodeKind::Sink;

            // Fallback so bad data doesn't UB the tree; treat as minor.
            return NodeKind::Minor;
        }

        static ClassId ParseClass(const std::string& s)
        {
            if (s == "Solar")    return ClassId::Solar;
            if (s == "Glacial")  return ClassId::Glacial;
            if (s == "Verdant")  return ClassId::Verdant;
            if (s == "Rift")     return ClassId::Rift;

            return ClassId::None;
        }

        JsonDataSource()
        {
            solar = LoadTreeFromFile("data/ascension/solar_ascension_tree.v1.json");
            rift = LoadTreeFromFile("data/ascension/rift_ascension_tree.v1.json");
        }

        const AscensionTreeDef& GetTree(ClassId cls) const override
        {
            switch (cls)
            {
            case ClassId::Solar:   return solar;
            case ClassId::Rift:    return rift;
            default:               return solar; // temp until others exist
            }
        }

        static AscensionTreeDef LoadTreeFromFile(const std::string& path)
        {
            std::ifstream in(path);
            if (!in) throw std::runtime_error("Failed to open ascension tree: " + path);

            nlohmann::json j;
            in >> j;

            AscensionTreeDef def{};
            def.schema = j.value("schema", "");
            def.cls = ParseClass(j.at("class").get<std::string>());
            def.maxResonancePoints = j.value("max_resonance_points", 0);

            const auto& nodesJson = j.at("nodes");
            for (const auto& nj : nodesJson)
            {
                NodeSlot slot = static_cast<NodeSlot>(nj.at("slot").get<int>());
                if (slot >= AscensionComponent::kNodeCount)
                    throw std::runtime_error("Ascension slot out of range in " + path);

                NodeDef n{};
                n.slot = slot;
                n.kind = ParseNodeKind(nj.at("kind").get<std::string>());
                n.rpCost = nj.at("rp_cost").get<int>();
                n.minLevel = nj.at("min_level").get<int>();

                if (nj.contains("prereq_slots"))
                {
                    for (int s : nj["prereq_slots"])
                        n.prereqSlots.push_back(static_cast<NodeSlot>(s));
                }

                if (nj.contains("grants"))
                {
                    const auto& g = nj["grants"];

                    if (g.contains("ability_group_unlock"))
                        n.abilityUnlockIds =
                        g["ability_group_unlock"].get<std::vector<std::string>>();

                    if (g.contains("ability_unlocks")) {
                        auto more = g["ability_unlocks"].get<std::vector<std::string>>();
                        n.abilityUnlockIds.insert(n.abilityUnlockIds.end(), more.begin(), more.end());
                    }

                    if (g.contains("target_ability"))
                        n.targetAbilityId = g["target_ability"].get<std::string>();

                    n.classScalarMul = g.value("solar_scalar_mul",
                        g.value("rift_scalar_mul", 1.0f));
                    n.classCritChanceBonus = g.value("solar_crit_chance_bonus",
                        g.value("rift_crit_chance_bonus", 0.0f));
                    n.willRegenMul = g.value("will_regen_mul", 1.0f);

                    n.aoeRadiusMul = g.value("solar_aoe_radius_mul",
                        g.value("rift_aoe_radius_mul", 1.0f));
                    n.aoeScalarMul = g.value("solar_aoe_scalar_mul",
                        g.value("rift_aoe_scalar_mul", 1.0f));
                    n.dotDurationMul = g.value("solar_dot_duration_mul", 1.0f);
                    n.dotScalarMul = g.value("solar_dot_scalar_mul", 1.0f);
                    n.shockPenetrationBonus = g.value("shock_penetration_bonus", 0.0f);
                    n.kineticAttackSpeedMul = g.value("kinetic_attack_speed_mul", 1.0f);
                    n.castSpeedMul = g.value("cast_speed_mul", 1.0f);

                    n.buffDurationMul = g.value("buff_duration_mul", 1.0f);
                    n.buffDamageMulBonus = g.value("radiant_damage_mul_bonus",
                        g.value("shock_damage_mul_bonus", 0.0f));

                    n.abilityScalarMul = g.value("scalar_vs_class_base_mul", 1.0f);
                    n.abilityCritBonusAdd = g.value("crit_bonus_add", 0.0f);
                    n.abilityConsumeMul = g.value("searing_consume_mul",
                        g.value("overloaded_consume_mul", 1.0f));
                    n.gcdReductionPct = g.value("gcd_reduction_pct", 0.0f);

                    n.isCornerstone = g.value("cornerstone_tag", false);
                }

                def.nodes[slot] = std::move(n);
                def.hasNode[slot] = true;
            }

            return def;
        }
    };

    const IDataSource& GetJsonClassTrees()
    {
        static JsonDataSource s;
        return s;
    }

} // namespace RF::Ascension
