#include "pch.h"

#include "../include/RiftAscension/AscensionJson.hpp"

#include "include/RiftShared/Ascension/Ascension.hpp"        // RF::kAscensionNodeCount
#include "include/RiftShared/Ascension/AscensionEnums.hpp"
#include "include/RiftShared/Ascension/AscensionTypes.hpp"

#include <nlohmann/json.hpp>
#include <fstream>
#include <stdexcept>
#include <algorithm>
#include <unordered_map>

namespace RF::Ascension {

    static NodeKind ParseNodeKind(const std::string& s)
    {
        if (s == "start")         return NodeKind::Start;
        if (s == "minor")         return NodeKind::Minor;
        if (s == "major")         return NodeKind::Major;
        if (s == "mastery")       return NodeKind::Mastery;
        if (s == "surge_mastery") return NodeKind::SurgeMastery;
        if (s == "capstone")      return NodeKind::Capstone;
        if (s == "utility")       return NodeKind::Utility;
        if (s == "sink")          return NodeKind::Sink;
        return NodeKind::Minor;
    }

    static ClassId ParseClass(const std::string& s)
    {
        if (s == "Solar")   return ClassId::Solar;
        if (s == "Glacial") return ClassId::Glacial;
        if (s == "Verdant") return ClassId::Verdant;
        if (s == "Rift")    return ClassId::Rift;
        return ClassId::None;
    }

    static const char* ClassToTag(ClassId c)
    {
        switch (c)
        {
        case ClassId::Solar:   return "Solar";
        case ClassId::Glacial: return "Glacial";
        case ClassId::Verdant: return "Verdant";
        case ClassId::Rift:    return "Rift";
        default:               return "None";
        }
    }

    static void ParseCooldownMods(const nlohmann::json& cdrJson, NodeDef& n)
    {
        auto addOne = [&](const nlohmann::json& obj)
            {
                TagCooldownMod m{};
                if (obj.contains("tags") && obj["tags"].is_array())
                    m.tags = obj["tags"].get<std::vector<std::string>>();

                std::sort(m.tags.begin(), m.tags.end());
                m.tags.erase(std::unique(m.tags.begin(), m.tags.end()), m.tags.end());

                m.cooldownRateMul = obj.value("cooldown_rate_mul", 1.0f);
                n.cooldownMods.push_back(std::move(m));
            };

        if (cdrJson.is_object())
        {
            addOne(cdrJson);
        }
        else if (cdrJson.is_array())
        {
            for (const auto& obj : cdrJson)
                if (obj.is_object())
                    addOne(obj);
        }
    }

    AscensionTreeDef LoadTreeFromFile(const std::string& path)
    {
        std::ifstream in(path);
        if (!in) throw std::runtime_error("Failed to open ascension tree: " + path);

        nlohmann::json j;
        in >> j;

        AscensionTreeDef def{};
        def.schema = j.value("schema", "");
        def.cls = ParseClass(j.at("class").get<std::string>());
        def.maxResonancePoints = j.value("max_resonance_points", 0);

        if (def.cls == ClassId::None)
            throw std::runtime_error("Invalid class in ascension tree: " + path);

        // Optional ID -> slot mapping for prereq validation
        std::unordered_map<std::string, NodeSlot> idToSlot;
        idToSlot.reserve(256);

        const auto& nodesJson = j.at("nodes");
        for (const auto& nj : nodesJson)
        {
            if (!nj.contains("id") || !nj["id"].is_string())
                throw std::runtime_error("Node missing 'id' in " + path);

            const std::string id = nj["id"].get<std::string>();

            const int slotInt = nj.at("slot").get<int>();
            if (slotInt < 0 || slotInt >= int(RF::kAscensionNodeCount))
                throw std::runtime_error("Ascension slot out of range in " + path);

            const NodeSlot slot = static_cast<NodeSlot>(slotInt);

            if (def.hasNode[slot])
                throw std::runtime_error("Duplicate node slot in " + path + " (slot " + std::to_string(slotInt) + ")");

            if (idToSlot.find(id) != idToSlot.end())
                throw std::runtime_error("Duplicate node id in " + path + " ('" + id + "')");

            idToSlot.emplace(id, slot);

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

                if (g.contains("class_tag"))
                {
                    const std::string tag = g.value("class_tag", "");
                    const char* expect = ClassToTag(def.cls);
                    if (!tag.empty() && tag != expect)
                        throw std::runtime_error("class_tag mismatch in " + path +
                            " (got '" + tag + "', expected '" + expect + "')");
                }

                if (g.contains("ability_group_unlock"))
                    n.abilityUnlockIds = g["ability_group_unlock"].get<std::vector<std::string>>();

                if (g.contains("ability_unlocks"))
                {
                    auto more = g["ability_unlocks"].get<std::vector<std::string>>();
                    n.abilityUnlockIds.insert(n.abilityUnlockIds.end(), more.begin(), more.end());
                }

                if (g.contains("target_ability"))
                    n.targetAbilityId = g["target_ability"].get<std::string>();
                n.willRegenMul = g.value("will_regen_mul", 1.0f);

                // Canonical class-wide modifiers (preferred)
                n.classScalarMul =
                    g.value("class_scalar_mul",
                        g.value("solar_scalar_mul",
                            g.value("rift_scalar_mul", 1.0f)));

                n.classCritChanceBonus =
                    g.value("class_crit_chance_bonus",
                        g.value("solar_crit_chance_bonus",
                            g.value("rift_crit_chance_bonus", 0.0f)));

                // AoE sizing/scaling (canonical-first)
                // NOTE: your JSON uses "class_aoe_scalar_mul" in Verdant right now; support it as an alias.
                n.aoeRadiusMul =
                    g.value("aoe_radius_mul",
                        g.value("solar_aoe_radius_mul",
                            g.value("rift_aoe_radius_mul", 1.0f)));

                n.aoeScalarMul =
                    g.value("aoe_scalar_mul",
                        g.value("class_aoe_scalar_mul",
                            g.value("solar_aoe_scalar_mul",
                                g.value("rift_aoe_scalar_mul", 1.0f))));

                // Buff/surge bonus damage (canonical-first)
                // Your Verdant JSON uses "buff_damage_mul_bonus"; support it.
                n.buffDamageMulBonus =
                    g.value("buff_damage_mul_bonus",
                        g.value("radiant_damage_mul_bonus",
                            g.value("shock_damage_mul_bonus", 0.0f)));


                {
                    const float legacySpell = g.value("aoe_radius_mul", 1.0f);
                    n.spellAoeRadiusMul = g.value("spell_aoe_radius_mul", legacySpell);

                    const float oldClassAoe = g.value("solar_aoe_radius_mul", g.value("rift_aoe_radius_mul", 1.0f));
                    if (oldClassAoe != 1.0f && !g.contains("spell_aoe_radius_mul") && !g.contains("aoe_radius_mul"))
                        n.spellAoeRadiusMul = oldClassAoe;

                    n.kineticAoeRadiusMul = g.value("kinetic_aoe_radius_mul", 1.0f);
                }

                n.dotDurationMul = g.value("solar_dot_duration_mul", 1.0f);
                n.dotScalarMul = g.value("solar_dot_scalar_mul", 1.0f);

                n.shockPenetrationBonus = g.value("shock_penetration_bonus", 0.0f);
                n.radiantPenetrationBonus = g.value("radiant_penetration_bonus", 0.0f);

                n.kineticAttackSpeedMul = g.value("kinetic_attack_speed_mul", 1.0f);
                n.castSpeedMul = g.value("cast_speed_mul", g.value("rift_cast_speed_mul", 1.0f));

                n.buffDurationMul = g.value("buff_duration_mul", 1.0f);
                n.radiantCritChanceBonus = g.value("radiant_crit_chance_bonus", 0.0f);

                n.abilityScalarMul = g.value("scalar_vs_class_base_mul", 1.0f);
                n.abilityCritBonusAdd = g.value("crit_bonus_add", g.value("crit_chance_bonus", 0.0f));
                n.abilityConsumeMul = g.value("searing_consume_mul", g.value("overloaded_consume_mul", 1.0f));
                n.gcdReductionPct = g.value("gcd_reduction_pct", 0.0f);

                n.isCornerstone = g.value("cornerstone_tag", false);
                n.penetrationBonusAdd = g.value("penetration_bonus_add", 0.0f);

                n.searingDurationMul = g.value("searing_duration_mul", 1.0f);
                n.extraSearingStacksOnCrit = g.value("extra_searing_stacks_on_crit", 0);

                n.overloadedDurationMul = g.value("overloaded_duration_mul", 1.0f);
                n.overloadedApplyChanceBonus = g.value("overloaded_apply_chance_bonus", 0.0f);

                n.nukeScalarMul = g.value("solar_nuke_scalar_mul", 1.0f);
                n.nukeCritChanceBonus = g.value("solar_nuke_crit_chance_bonus", 0.0f);

                n.chainRangeMul = g.value("rift_chain_range_mul", 1.0f);
                n.chainScalarMul = g.value("rift_chain_scalar_mul", 1.0f);

                n.locusRadiusMul = g.value("rift_locus_radius_mul", 1.0f);
                n.locusPulseScalarMul = g.value("rift_locus_pulse_scalar_mul", 1.0f);

                n.forkScalarOfPrimaryMul = g.value("fork_scalar_of_primary_mul", 1.0f);

                if (g.contains("cdr_for_tags_bonus"))
                    ParseCooldownMods(g["cdr_for_tags_bonus"], n);
            }

            // Optional prereq consistency check if prereq_ids is present
            if (nj.contains("prereq_ids") && nj["prereq_ids"].is_array())
            {
                const auto& ids = nj["prereq_ids"];
                if (ids.size() != n.prereqSlots.size())
                    throw std::runtime_error("prereq_ids/prereq_slots size mismatch in " + path);

                for (std::size_t i = 0; i < ids.size(); ++i)
                {
                    const std::string pid = ids[i].get<std::string>();
                    auto it = idToSlot.find(pid);
                    if (it == idToSlot.end())
                        throw std::runtime_error("prereq_id not found in same file (" + pid + ") in " + path);

                    if (it->second != n.prereqSlots[i])
                        throw std::runtime_error("prereq_ids/prereq_slots mismatch for '" + pid + "' in " + path);
                }
            }

            def.nodes[slot] = std::move(n);
            def.hasNode[slot] = true;
        }

        return def;
    }

} // namespace RF::Ascension
