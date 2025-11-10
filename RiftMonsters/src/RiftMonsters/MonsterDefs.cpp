// SPDX-License-Identifier: MIT
#include "pch.h"
#include "../../include/RiftMonsters/MonsterDefs.hpp"
#include <algorithm>
#include <fstream>
#include <sstream>

// If you already use nlohmann/json elsewhere, reuse it:
#include <nlohmann/json.hpp>
using json = nlohmann::json;

namespace RFMon {

    static inline std::string low(std::string s) { for (char& c : s) c = (char)tolower((unsigned char)c); return s; }

    Archetype ParseArchetype(const std::string& s_) {
        auto s = low(s_);
        if (s == "shattered") return Archetype::Shattered;
        if (s == "normal") return Archetype::Normal;
        if (s == "elite") return Archetype::Elite;
        if (s == "voidtouched" || s == "void-named" || s == "void_named" || s == "unique") return Archetype::Voidtht_Named;
        if (s == "worldgeneral" || s == "world_general") return Archetype::WorldGeneral;
        if (s == "dungeonboss" || s == "dungeon_boss") return Archetype::DungeonBoss;
        if (s == "dungeonmob" || s == "dungeon_mob") return Archetype::DungeonMob;
        if (s == "raidboss" || s == "raid_boss") return Archetype::RaidBoss;
        if (s == "raidmob" || s == "raid_mob") return Archetype::RaidMob;
        return Archetype::Special;
    }
    Species ParseSpecies(const std::string& s_) {
        auto s = low(s_);
        if (s == "beastkin")   return Species::Beastkin;
        if (s == "constructs" || s == "construct") return Species::Constructs;
        if (s == "humanoids" || s == "humanoid")  return Species::Humanoids;
        if (s == "aberrations" || s == "aberration")return Species::Aberrations;
        if (s == "spectrals" || s == "spectral") return Species::Spectrals;
        return Species::Colossi;
    }
    Element ParseElement(const std::string& s_) {
        auto s = low(s_);
        if (s == "solar")   return Element::Solar;
        if (s == "glacial") return Element::Glacial;
        if (s == "verdant") return Element::Verdant;
        return Element::Rift;
    }
    VoidState ParseVoidState(const std::string& s_) {
        auto s = low(s_);
        if (s == "none" || s == "elemental") return VoidState::None;
        if (s == "voidsingle" || s == "void_single") return VoidState::VoidSingle;
        if (s == "voiddual" || s == "void_dual")   return VoidState::VoidDual;
        return VoidState::PureVoid;
    }

    static Power ParsePower(const json& jp) {
        Power p{};
        if (jp.contains("void") && jp["void"].is_string())
            p.voidState = ParseVoidState(jp["void"].get<std::string>());
        if (jp.contains("elements") && jp["elements"].is_array()) {
            p.numElements = (uint8_t)std::min<size_t>(2, jp["elements"].size());
            for (size_t i = 0; i < p.numElements; i++)
                p.elements[i] = ParseElement(jp["elements"][i].get<std::string>());
        }
        return p;
    }

    static void from_json(const json& j, MonsterDef& d) {
        d.id = j.at("id").get<std::string>();
        d.sid = StableId(d.id);
        d.name = j.value("name", d.id);

        d.archetype = ParseArchetype(j.at("archetype").get<std::string>());
        d.power = ParsePower(j.at("power"));
        d.species = ParseSpecies(j.at("species").get<std::string>());

        auto lr = j.value("level_range", std::vector<int>{1, 5});
        if (lr.size() >= 2) d.levelRange = { (uint16_t)lr[0], (uint16_t)lr[1] };

        std::string sz = low(j.value("size", "medium"));
        if (sz == "small") d.size = SizeClass::Small; else
            if (sz == "large") d.size = SizeClass::Large; else
                if (sz == "colossus") d.size = SizeClass::Colossus; else d.size = SizeClass::Medium;

        d.aiPreset = j.value("ai", "");

        if (j.contains("spawn_tags"))
            d.spawnTags = j["spawn_tags"].get<std::vector<std::string>>();
        if (j.contains("loot_tags"))
            d.lootTags = j["loot_tags"].get<std::vector<std::string>>();

        if (j.contains("base")) {
            const auto& b = j["base"];
            d.baseHP = b.value("hp", 100.f);
            d.baseDPS = b.value("dps", 10.f);
            d.baseArmor = b.value("armor", 0.f);
            d.baseWill = b.value("will", 0.f);
        }
        if (j.contains("mul")) {
            const auto& m = j["mul"];
            d.hpMul = m.value("hp", 1.f);
            d.dpsMul = m.value("dps", 1.f);
            d.armorMul = m.value("armor", 1.f);
            d.willMul = m.value("will", 1.f);
        }
    }

    bool LoadMonstersFromJsonFile(const char* path, MonsterDB& out, std::string* err) {
        std::ifstream f(path, std::ios::binary);
        if (!f) { if (err) *err = "open failed"; return false; }
        std::ostringstream ss; ss << f.rdbuf();
        json root = json::parse(ss.str(), nullptr, true);

        if (!root.is_object() || !root.contains("schema") || !root.contains("monsters")) {
            if (err) *err = "bad schema";
            return false;
        }
        out.defs.clear(); out.bySid.clear();
        for (const auto& jm : root["monsters"]) {
            MonsterDef d; from_json(jm, d);
            out.bySid[d.sid] = out.defs.size();
            out.defs.push_back(std::move(d));
        }
        return true;
    }

} // namespace RFMon
